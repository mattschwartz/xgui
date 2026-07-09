#include "GUILoader.h"
#include "XGUI.h"
#include "AssetLoader.h"
#include "LuaLoader.h"
#include "UTime.h"

static const int UIParentWidth = 1280;
static const int UIParentHeight = 768;

using namespace XGUI;

namespace schema
{
	inline constexpr std::string_view Event = "Event";
	inline constexpr std::string_view View = "View";
	inline constexpr std::string_view Panel = "Panel";
	inline constexpr std::string_view Component = "Component";
	inline constexpr std::string_view Text = "Text";
	inline constexpr std::string_view GridLayout = "GridLayout";
}

static string WithScopePrefix(const string& ScopePrefix, const string& Value)
{
	// Regular old value
	if (ScopePrefix.empty() || !ContainsBindingExpression(Value))
	{
		return Value;
	}

	string Result;
	bool bOpenBrace = false;

	string Iter = UString::Replace(Value, "$.", "");

	for (auto& c : Iter)
	{
		Result += c; // always append even if it's a brace to preserve the expression
		if (c == '{')
		{
			bOpenBrace = true;
			Result += ScopePrefix + ".";
		}
		else if (bOpenBrace && c == '}')
		{
			bOpenBrace = false;
		}
	}

	return Result;
}

unique_ptr<GUI> GUILoader::CreateGUI(const sol::table& Props) const
{
	try
	{
		auto G = make_unique<GUI>();
		const_cast<GUILoader*>(this)->Filepaths.clear();
		const_cast<GUILoader*>(this)->FileWatchers.clear();

		sol::state_view lua(LuaLoader::Only().GetLuaState());
		auto View = make_shared<ViewHandle>("$app", lua.create_table_with(
			"player", lua.create_table_with(
				"name", "cassiius"
			)
		));
		View->SetScope("$input", sol::lua_nil);
		G->GetRoot()->SetBounds({ 0,0,UIParentWidth,UIParentHeight });
		G->GetRoot()->View = View;

		shared_ptr<Element> ParentWidget = make_shared<Element>("parent", make_unique<FWidget>());
		G->GetRoot()->AddChild(ParentWidget);
		LoadView(ParentWidget, Filepath, sol::lua_nil, "");
		RecalculatePaintOrder(*G);
		return G;
	}
	catch (const XGUI::error& e)
	{
		SDL_LogError(0, "Failed to load gui: '%s'", e.what());
		return nullptr;
	}
}

static bool DidFileChange(const string& Filepath, filesystem::file_time_type LastWriteTime)
{
	auto WriteTime = filesystem::last_write_time(Filepath);
	return WriteTime > LastWriteTime;
}

vector<string> XGUI::GUILoader::StaleFilepaths() const
{
	vector<string> Result;
	for (auto& fp : Filepaths)
	{
		if (FileWatchers.find(fp) != FileWatchers.end())
		{
			auto LastWriteTime = FileWatchers.at(fp)->LastWriteTime;
			if (DidFileChange(fp, LastWriteTime))
			{
				Result.push_back(fp);
			}
		}
	}
	return Result;
}

void XGUI::GUILoader::Reload(GUI& G, const vector<string>& FilepathsToReload)
{
	auto Start = Time::GetCurrentTimeMillis();
	for (auto& fp : FilepathsToReload)
	{
		unique_ptr<FElementTracker>& FET = FileWatchers[fp];
		FET->LastWriteTime = filesystem::last_write_time(fp); // reset time after reload

		auto It = FileWatchers.find(fp);
		if (It != FileWatchers.end())
		{
			weak_ptr<Element> Root = FileWatchers[fp]->Root;
			if (auto RootPtr = Root.lock())
			{
				RootPtr->Children.clear(); // remove childrens

				// reload that filepath specifically and re-mount
				LoadView(RootPtr, FET->RootFilepath, FET->SeedData, FET->ScopePrefix);
			}
		}
	}
	auto End = Time::GetCurrentTimeMillis();
	SDL_Log("Reload took %dms", (int) (End - Start));

	RecalculatePaintOrder(G);

	// todo - we can clean up any stale references if we want, but it's only a little bit optimization
}

void XGUI::GUILoader::LoadView(
	shared_ptr<Element> RootElement,
	const string Filepath,
	sol::table SeedData,
	const string ScopePrefix
) const
{
	pugi::xml_document XDoc;
	auto XResult = XDoc.load_file(Filepath.c_str());
	if (!XResult)
	{
		throw XGUI::error(format("XML loading of filepath='{}' failed: {}", Filepath, XResult.description()));
	}

	pugi::xml_node RootNode = XDoc.first_child();
	string Type = RootNode.name();
	if (Type != schema::View)
	{
		throw XGUI::error(format("Root node of '{}' must be a View, but it was a '{}'", Filepath, Type));
	}

	string ControllerName = RootNode.attribute("controller").value();
	string ScopeName = RootNode.attribute("scopeName").value();
	string KeyHandlerName = RootNode.attribute("onKeyPressed").value();

	ViewHandle::ScopeContext Inherited;
	auto Parent = RootElement->GetParent();
	if (Parent && Parent->GetView())
	{
		Inherited = Parent->GetView()->GetScopeContext();
	}

	auto View = make_shared<ViewHandle>("$" + ScopeName, Inherited);

	if (!KeyHandlerName.empty())
	{
		RootElement->Handlers.bSupportsKeyEvents = true;
		RootElement->Handlers.OnKeyPressed = KeyHandlerName;
	}

	// store reconstruction data for hot reloading
	auto LastWriteTime = filesystem::last_write_time(Filepath);
	const_cast<GUILoader*>(this)->Filepaths.insert(Filepath);
	const_cast<GUILoader*>(this)->FileWatchers[Filepath] = make_unique<FElementTracker>(
		Filepath, LastWriteTime, SeedData, ScopePrefix, RootElement);

	// load the controller if it exists
	// and establish a View
	if (!ControllerName.empty())
	{
		auto Asset = LoadAsset(ControllerName);
		if (!Asset)
		{
			throw XGUI::error(format("Missing controller {}", ControllerName));
		}

		string ControllerFilepath = Asset->Filepath;
		lua_State* L = LuaLoader::Only().GetLuaState();
		sol::state_view lua(L);

		sol::protected_function_result FactoryResult = lua.safe_script_file(ControllerFilepath,
			sol::script_pass_on_error);
		if (!FactoryResult.valid())
		{
			sol::error e = FactoryResult;
			throw XGUI::error(format("Invalid Lua script file: '{}': {}",
				ControllerFilepath, e.what()));
		}
		if (FactoryResult.get_type() != sol::type::function)
		{
			throw XGUI::error(format("Invalid Lua script file: '{}' did not return a function", ControllerFilepath));
		}

		sol::protected_function Factory = FactoryResult;

		// seed data is passed in, gives the controller a chance to read or
		// reject it. may be nil
		sol::protected_function_result FnResult = Factory(View.get(), SeedData);
		if (!FnResult.valid())
		{
			sol::error e = FnResult;
			throw XGUI::error(format("Factory failed to construct: {}", e.what()));
		}

		if (FnResult.get_type() != sol::type::table)
		{
			throw XGUI::error("Controller is not a table");
		}

		sol::table TblResult = FnResult;
		auto Controller = make_unique<FController>(ControllerFilepath, TblResult);

		// collect all the registered events
		for (auto& Event : RootNode.children(schema::Event.data()))
		{
			string Name = Event.attribute("name").value(); // the event's topic name
			string HandlerName = Event.attribute("handler").value(); // the lua handler name

			sol::object ObjHandler = Controller->Controller[HandlerName];
			if (ObjHandler.is<sol::protected_function>())
			{
				sol::protected_function FnHandler = ObjHandler;
				View->RegisterEvent(Name, FnHandler);
			}
			else
			{
				throw XGUI::error(format("Handler '{}' does not exist for event '{}'", HandlerName, Name));
			}
		}

		View->SetController(move(Controller));
		auto LastWriteTime = filesystem::last_write_time(ControllerFilepath);
		const_cast<GUILoader*>(this)->Filepaths.insert(ControllerFilepath);
		const_cast<GUILoader*>(this)->FileWatchers[ControllerFilepath] = make_unique<FElementTracker>(
			Filepath, LastWriteTime, SeedData, ScopePrefix, RootElement);
	}
	else if (SeedData != sol::lua_nil) // no controller, but has seed data
	{
		View->SetModel(SeedData);
	}

	RootElement->View = move(View); View = nullptr;

	// load the childrens
	for (auto Child : RootNode)
	{
		auto El = AddChildElement(RootElement.get(), Child, "", ScopePrefix);
		if (El)
			RootElement->AddChild(move(El));
	}
}

shared_ptr<Element> XGUI::GUILoader::LoadComponent(Element* Parent, const string& Filepath, const string DataIndex, const string Id, const string ScopePrefix) const
{
	auto El = make_shared<Element>(Id, make_unique<FWidget>());

	// Data may/may not be specified. we'll add it if it is
	sol::table Data;
	if (!DataIndex.empty())
	{
		string ModelIndex;
		if (DataIndex == "{.}")
		{
			ModelIndex = ScopePrefix;
		}
		else if (DataIndex.size() > 3)
		{
			ModelIndex = DataIndex.substr(1, DataIndex.size() - 2);
		}

		// Make sure the parent has data first
		if (Parent->GetView() && !ModelIndex.empty())
		{
			sol::table Submodel = Parent->GetView()->FindInModel<sol::table>(ModelIndex);
			El->SetModelIndex(ModelIndex);
			if (Submodel.valid())
			{
				Data = Submodel;
			}
			else
			{
				Data = sol::lua_nil;
			}
		}
	}

	LoadView(El, Filepath, Data, "");
	return El;
}

shared_ptr<Element> GUILoader::AddChildElement(
	Element* Parent,
	pugi::xml_node Node,
	const string IdOverride,
	const string& ScopePrefix) const
{
	if (!Parent || !Node)
	{
		SDL_Log("Unexpected empty parent or node");
		return nullptr;
	}

	if (strncmp(Node.name(), "Panel", 5) == 0)
	{
		return GetPanel(Parent, Node, IdOverride, ScopePrefix);
	}
	else if (string(Node.name()) == schema::Component)
	{
		string Id;
		if (IdOverride.empty())
		{
			Id = Node.attribute("id").value();
		}
		else
		{
			Id = IdOverride;
		}
		// find and load src xml
		string FileName = Node.attribute("src").value();
		auto Asset = LoadAsset(FileName);
		if (!Asset)
		{
			throw XGUI::error(format("Failed to load component src='%s'", FileName.c_str()));
		}
		string& Filepath = Asset->Filepath;
		string DataIndex = Node.attribute("data").value();

		auto El = LoadComponent(Parent, Filepath, DataIndex, Id, ScopePrefix);
		string SizeStr = Node.attribute("size").value();
		string PositionStr = Node.attribute("position").value();
		if (!SizeStr.empty())
		{
			El->SetSize(Dim(SizeStr));
		}
		if (!PositionStr.empty())
		{
			El->SetPosition(Dim(PositionStr));
		}
		return El;
	}
	else if (string(Node.name()) == schema::Text)
	{
		return GetText(Parent, Node, IdOverride, ScopePrefix);
	}
	else if (string(Node.name()) == schema::GridLayout)
	{
		return AddGridLayout(Parent, Node, ScopePrefix);
	}
	else if (string(Node.name()) == schema::View)
	{
		throw XGUI::error("View may only appear as a Root element");
	}
	else if (string(Node.name()) != schema::Event) // event silently ignored
	{
		SDL_Log("Ignoring unknown child: %s", Node.name());
	}

	return nullptr;
}

shared_ptr<Element> GUILoader::GetPanel(Element* Parent, pugi::xml_node& Node, const string& IdOverride, const string& ScopePrefix) const
{
	XWidget X(Node);
	shared_ptr<Element> WNode = X.GetElement(IdOverride, ScopePrefix);
	Element* WNodePtr = WNode.get();
	WNode->View = Parent->View;

	string TooltipSrc = Node.attribute("tooltip").value();
	if (!TooltipSrc.empty())
	{
		auto Asset = LoadAsset(TooltipSrc);
		if (!Asset) throw XGUI::error(format("Invalid tooltip: {}", TooltipSrc));
		string TooltipFilepath = Asset->Filepath;
		string TooltipData = Node.attribute("tooltipData").value();

		string DataIndex = WithScopePrefix(ScopePrefix, TooltipData);

		if (TooltipData == "{.}")
		{
			DataIndex = "{" + ScopePrefix + "}"; // turns into eg the literal `$.creatures.1`
		}
		else
		{
			DataIndex = WithScopePrefix(ScopePrefix, TooltipData);
		}

		auto Tooltip = LoadComponent(WNode.get(), TooltipFilepath, DataIndex, WNode->GetId() + "#tooltip", ScopePrefix);
		// we don't addChild because we don't want the tooltip actually mounted
		// but it needs a parent to compare its size and position to
		Tooltip->Parent = WNode.get();
		WNode->Tooltip = Tooltip;
	}

	for (auto Child : Node)
	{
		string Id = Child.attribute("id").value();
		auto El = AddChildElement(WNodePtr, Child, Id, ScopePrefix);
		if (El)
			WNode->AddChild(move(El));
	}
	return WNode;
}

shared_ptr<Element> GUILoader::GetText(Element* Parent, pugi::xml_node& Node, const string& IdOverride, const string& ScopePrefix) const
{
	XWidget X(Node);
	shared_ptr<Element> WNode = X.GetElement(IdOverride, ScopePrefix);
	WNode->View = Parent->View;

	return WNode;
}

shared_ptr<Element> GUILoader::AddGridLayout(Element* Parent, pugi::xml_node& Node, const string& ScopePrefix) const
{
	XGridLayout X(Node);
	const int Columns = X.Columns();
	const int Rows = X.Rows();
	auto Gutter = X.Gutter();
	Dim CellSize = X.CellSize();
	const string DataCollection = X.DataCollection();

	auto sz = distance(Node.children().begin(), Node.children().end());
	if (sz != 1)
	{
		SDL_LogError(0, "GridLayout must have exactly 1 child");
		return nullptr;
	}

	auto id = Node.first_child().attribute("id").value();
	for (auto r = 0, i = 1; r < Rows; ++r)
	{
		for (int c = 0; c < Columns; ++c, ++i)
		{
			string CollectionScopeName;
			// Nested scope oh goody
			if (!ScopePrefix.empty() && DataCollection.size() >= 3)
			{
				// $.dataCollection.1.childDataCollection.1
				CollectionScopeName = format("{}.{}.{}", ScopePrefix, DataCollection.substr(1, DataCollection.size() - 2), i);
			}
			else if (DataCollection.size() >= 3)
			{
				CollectionScopeName = format("{}.{}", DataCollection.substr(1, DataCollection.size() - 2), i);
			}
			else if (ScopePrefix.empty() && DataCollection.empty())
			{
				// ignore
			}
			else
			{
				throw XGUI::error(format("Invalid Scope: '{}' and/or dataCollection: '{}'", ScopePrefix, string(DataCollection)));
			}

			string ChildId = format("{}#{}", id, i);
			auto El = AddChildElement(Parent, Node.first_child(), ChildId, CollectionScopeName);
			if (El->ModelIndex.empty())
			{
				El->SetModelIndex(CollectionScopeName);
			}
			El->SetSize(CellSize);
			El->SetPosition(Dim{ c * CellSize.rel1, r * CellSize.rel2, c * (CellSize.abs1 + Gutter.first), r * (CellSize.abs2 + Gutter.second) });
			Parent->AddChild(move(El));
		}
	}
	return nullptr;
}

static void AddChild(vector<weak_ptr<Element>>& Result, shared_ptr<Element> Elem)
{
	for (auto& Child : Elem->GetChildren())
	{
		bool IsInteractive = Child->ReceivesFocus() || Child->SupportsKeyEvents() || Child->SupportsMouseEvents() || Child->HasTooltip() || Child->IsModal();
		if (IsInteractive)
		{
			// element is interactive
			Result.push_back(Child);
		}
		AddChild(Result, Child);
	}
}

void XGUI::GUILoader::RecalculatePaintOrder(GUI& G) const
{
	vector<weak_ptr<Element>> Result;

	for (auto& Child : G.Root->GetChildren())
	{
		AddChild(Result, Child);
	}

	G.ReversePaintOrder = Result;
	std::ranges::reverse(G.ReversePaintOrder);
}

Dim XGUI::XGridLayout::CellSize() const
{
	string Str = Node.attribute("cellSize").value();
	if (Str.empty())
	{
		return Dim{ 1,1,0,0 };
	}
	return Dim(Str);
}

pair<int, int> XGUI::XGridLayout::Gutter() const
{
	static auto DefaultGutter = pair<int, int>{ 5, 5 };

	string GutterTupleStr = Node.attribute("gutter").value();
	auto Parts = UString::Split(GutterTupleStr);

	if (Parts.size() != 2)
	{
		return DefaultGutter;
	}

	string XStr = Parts[0];
	string YStr = Parts[1];
	try
	{
		return {
			stoi(XStr),
			stoi(YStr)
		};
	}
	catch (invalid_argument)
	{
		SDL_LogError(0, "String not an int: '%s'", XStr.c_str());
		return DefaultGutter;
	}
	catch (out_of_range)
	{
		SDL_LogError(0, "number out of range: '%s'", XStr.c_str());
		return DefaultGutter;
	}
}

shared_ptr<Element> XWidget::GetElement(const string& IdOverride, const string& ScopePrefix) const
{
	auto Widget = make_unique<FWidget>();
	string ElementId;
	if (IdOverride.empty())
	{
		ElementId = Id();
	}
	else
	{
		ElementId = IdOverride;
	}
	FWidget* WidgetPtr = Widget.get();
	auto Node = make_shared<Element>(ElementId, move(Widget));

	Node->SetInputHandlers(FInputHandlers{
		OnMouseMoved(), OnMouseEntered(), OnMouseExited(), OnMouseClicked(),
		OnKeyPressed(), OnFocus(), OnBlur()
		});
	Node->SetModal(Modal());

	string texture = Texture(ScopePrefix);
	if (!ContainsBindingExpression(texture))
	{
		Node->SetTexture(texture);
	}
	else
	{
		unique_ptr<IRuntimeBinding> Binding = ScalarRuntimeBinding<string>::FromExpression(texture, &FWidget::Texture);
		Node->SetTexture(move(Binding));
	}

	string text = Text(ScopePrefix);
	if (!ContainsBindingExpression(text))
	{
		Node->SetText(text);
	}
	else
	{
		unique_ptr<IRuntimeBinding> Binding = ScalarRuntimeBinding<string>::FromExpression(text, &FWidget::Text);
		Node->SetText(move(Binding));
	}

	string colorStr = Color(ScopePrefix);
	if (!ContainsBindingExpression(colorStr))
	{
		Node->SetColor(XGUI::Color(colorStr));
	}
	else
	{
		unique_ptr<IRuntimeBinding> Binding = ColorRuntimeBinding::FromExpression(Color(ScopePrefix), &FWidget::Color);
		Node->SetColor(move(Binding));
	}

	string bgColorStr = BackgroundColor(ScopePrefix);
	if (!ContainsBindingExpression(bgColorStr))
	{
		Node->SetBackgroundColor(XGUI::Color(bgColorStr));
	}
	else
	{
		unique_ptr<IRuntimeBinding> Binding = ColorRuntimeBinding::FromExpression(BackgroundColor(ScopePrefix), &FWidget::BackgroundColor);
		Node->SetBackgroundColor(move(Binding));
	}

	string borderColorStr = BorderColor(ScopePrefix);
	if (!ContainsBindingExpression(borderColorStr))
	{
		Node->SetBorderColor(XGUI::Color(borderColorStr));
	}
	else
	{
		unique_ptr<IRuntimeBinding> Binding = ColorRuntimeBinding::FromExpression(BorderColor(ScopePrefix), &FWidget::BorderColor);
		Node->SetBorderColor(move(Binding));
	}

	string borderStr = BorderSize(ScopePrefix);
	if (!ContainsBindingExpression(borderStr))
	{
		if (UString::IsInt(borderStr))
		{
			Node->SetBorderSize(stoi(borderStr));
		}
		else
		{
			Node->SetBorderSize(0);
		}
	}
	else
	{
		auto Binding = ScalarRuntimeBinding<int>::FromExpression(BorderSize(ScopePrefix), &FWidget::BorderSize);
		Node->SetBorderSize(move(Binding));
	}

	Node->SetLayer(Layer());

	string visibleStr = Visible(ScopePrefix);
	if (!ContainsBindingExpression(visibleStr))
	{
		Node->SetVisible(visibleStr != "false");
	}
	else
	{
		auto Binding = ScalarRuntimeBinding<bool>::FromExpression(Visible(ScopePrefix), &FWidget::bVisible);
		Node->SetVisible(move(Binding));
	}

	string fontSizeStr = FontSize(ScopePrefix);
	if (!ContainsBindingExpression(fontSizeStr))
	{
		if (UString::IsInt(fontSizeStr))
		{
			Node->SetFontSize(stoi(fontSizeStr));
		}
		else
		{
			Node->SetFontSize(14);
		}
	}
	else
	{
		Node->SetFontSize(ScalarRuntimeBinding<int>::FromExpression(FontSize(ScopePrefix), &FWidget::FontSize));
	}

	string wrapStr = Wrap(ScopePrefix);
	if (!ContainsBindingExpression(wrapStr))
	{
		Node->SetWrap(wrapStr != "false");
	}
	else
	{
		Node->SetWrap(ScalarRuntimeBinding<bool>::FromExpression(Wrap(ScopePrefix), &FWidget::bWrap));
	}

	string positionStr = Position(ScopePrefix);
	if (!ContainsBindingExpression(positionStr))
	{
		Node->SetPosition(XGUI::Dim(positionStr));
	}
	else
	{
		Node->SetPosition(DimRuntimeBinding::FromExpression(Position(ScopePrefix), &FWidget::Position));
	}

	string sizeStr = Size(ScopePrefix);
	if (!ContainsBindingExpression(sizeStr))
	{
		Node->SetSize(XGUI::Dim(sizeStr));
	}
	else
	{
		Node->SetSize(DimRuntimeBinding::FromExpression(Size(ScopePrefix), &FWidget::Size));
	}

	string textAlignStr = TextAlign(ScopePrefix);
	if (!ContainsBindingExpression(textAlignStr))
	{
		if (textAlignStr == "RIGHT")
		{
			Node->SetTextAlign(ETextAlignment::Right);
		}
		else if (textAlignStr == "CENTER")
		{
			Node->SetTextAlign(ETextAlignment::Center);
		}
		else
		{
			Node->SetTextAlign(ETextAlignment::Left);
		}
	}
	else
	{
		Node->SetTextAlign(ETextAlignment::Left);
	}

	return Node;
}

/// ====================================
/// ========== single parsers ==========
/// ====================================

static string DefaultColor = "0,0,0,0";
static string DefaultSize = "1,1,0,0";
static string DefaultPosition = "0,0,0,0";
static string DefaultFontSize = "14";

string XWidget::Texture(const string& ScopePrefix) const
{
	string Expression = Node.attribute("texture").value();
	if (Expression.empty())
	{
		return "";
	}
	return WithScopePrefix(ScopePrefix, Expression);
}
string XWidget::BackgroundColor(const string& ScopePrefix) const
{
	string Expression = Node.attribute("backgroundColor").value();
	if (Expression.empty())
	{
		return DefaultColor;
	}
	return WithScopePrefix(ScopePrefix, Expression);
}
string XWidget::BorderColor(const string& ScopePrefix) const
{
	string Expression = Node.attribute("borderColor").value();
	if (Expression.empty())
	{
		return DefaultColor;
	}
	return WithScopePrefix(ScopePrefix, Expression);
}
string XWidget::Color(const string& ScopePrefix) const
{
	string Expression = Node.attribute("color").value();
	if (Expression.empty())
	{
		return DefaultColor;
	}
	return WithScopePrefix(ScopePrefix, Expression);
}
string XWidget::BorderSize(const string& ScopePrefix) const
{
	string Expression = Node.attribute("borderSize").value();
	if (Expression.empty())
	{
		return "0";
	}
	return WithScopePrefix(ScopePrefix, Expression);
}
string XWidget::Visible(const string& ScopePrefix) const
{
	string Expression = Node.attribute("visible").value();
	if (Expression.empty())
	{
		return "true";
	}
	return WithScopePrefix(ScopePrefix, Expression);
}
int XWidget::Layer() const
{
	return Node.attribute("layer").as_int();
}

string XWidget::Text(const string& ScopePrefix) const
{
	string Expression = Node.attribute("text").value();
	if (Expression.empty())
	{
		return "";
	}
	return WithScopePrefix(ScopePrefix, Expression);
}
string XWidget::FontSize(const string& ScopePrefix) const
{
	string Expression = Node.attribute("fontSize").value();
	if (Expression.empty())
	{
		return DefaultFontSize;
	}
	return WithScopePrefix(ScopePrefix, Expression);
}
string XWidget::Wrap(const string& ScopePrefix) const
{
	string Expression = Node.attribute("wrap").value();
	if (Expression.empty())
	{
		return "true";
	}
	return WithScopePrefix(ScopePrefix, Expression);
}

string XWidget::Position(const string& ScopePrefix) const
{
	string Expression = Node.attribute("position").value();
	if (Expression.empty())
	{
		return DefaultPosition;
	}
	return WithScopePrefix(ScopePrefix, Expression);
}
string XWidget::Size(const string& ScopePrefix) const
{
	string Expression = Node.attribute("size").value();
	if (Expression.empty())
	{
		return DefaultSize;
	}
	return WithScopePrefix(ScopePrefix, Expression);
}
string XWidget::TextAlign(const string& ScopePrefix) const
{
	string Expression = Node.attribute("textAlign").value();
	if (Expression.empty())
	{
		return "LEFT";
	}
	return WithScopePrefix(ScopePrefix, Expression);
}

bool XGUI::XWidget::Modal() const
{
	return Node.attribute("modal").as_bool();
}

std::optional<string> XGUI::XWidget::OnMouseMoved() const
{
	string HandlerName = Node.attribute("onMouseMoved").value();
	if (HandlerName.empty())
	{
		return std::nullopt;
	}
	return HandlerName;
}

std::optional<string> XGUI::XWidget::OnMouseEntered() const
{
	string HandlerName = Node.attribute("onMouseEntered").value();
	if (HandlerName.empty())
	{
		return std::nullopt;
	}
	return HandlerName;
}

std::optional<string> XGUI::XWidget::OnMouseExited() const
{
	string HandlerName = Node.attribute("onMouseExited").value();
	if (HandlerName.empty())
	{
		return std::nullopt;
	}
	return HandlerName;
}

std::optional<string> XGUI::XWidget::OnMouseClicked() const
{
	string HandlerName = Node.attribute("onMouseClicked").value();
	if (HandlerName.empty())
	{
		return std::nullopt;
	}
	return HandlerName;
}

std::optional<string> XGUI::XWidget::OnKeyPressed() const
{
	string HandlerName = Node.attribute("onKeyPressed").value();
	if (HandlerName.empty())
	{
		return std::nullopt;
	}
	return HandlerName;
}

std::optional<string> XGUI::XWidget::OnFocus() const
{
	string HandlerName = Node.attribute("onFocus").value();
	if (HandlerName.empty())
	{
		return std::nullopt;
	}
	return HandlerName;
}

std::optional<string> XGUI::XWidget::OnBlur() const
{
	string HandlerName = Node.attribute("onBlur").value();
	if (HandlerName.empty())
	{
		return std::nullopt;
	}
	return HandlerName;
}

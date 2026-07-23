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
		auto Start = Time::GetCurrentTimeMillis();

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
		LoadView(ParentWidget, View.get(), Filepath, sol::lua_nil, "", sol::lua_nil);
		RecalculatePaintOrder(*G);

		auto End = Time::GetCurrentTimeMillis();
		SDL_Log("Load took %dms", (int)(End - Start));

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
		if (auto It = FileWatchers.find(fp); It != FileWatchers.end())
		{
			if (It->second.empty()) continue;

			auto LastWriteTime = FileWatchers.at(fp)[0]->LastWriteTime;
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
		auto It = FileWatchers.find(fp);
		if (It != FileWatchers.end())
		{
			vector<unique_ptr<FElementTracker>> Iter = move(It->second);
			FileWatchers.erase(It);
			if (auto Fpit = Filepaths.find(fp); Fpit != Filepaths.end()) Filepaths.erase(Fpit);

			for (auto& FET : Iter)
			{
				FET->LastWriteTime = filesystem::last_write_time(fp); // reset time after reload

				if (auto Root = FET->Root.lock())
				{
					Root->Children.clear(); // remove childrens
					auto Parent = Root->GetParent();

					if (Parent && !FET->DataIndex.empty())
					{
						// re-pull data
						auto Data = Parent->GetView()->FindInModel<sol::table>(FET->DataIndex);
						LoadView(Root, Parent->GetView(), FET->RootFilepath, Data, FET->DataIndex, FET->Props);
						Root->GetView()->SetDataResolver(Parent->GetView(), FET->DataIndex);
						Root->GetView()->Scopes["$super"] = Parent->GetView()->Scopes[AnonymousScope];
					}
					else if (Parent)
					{
						LoadView(Root, Parent->GetView(), FET->RootFilepath, sol::lua_nil, FET->DataIndex, FET->Props);
						Root->GetView()->Scopes["$super"] = Parent->GetView()->Scopes[AnonymousScope];
					}
					else
					{
						LoadView(Root, nullptr, FET->RootFilepath, sol::lua_nil, FET->DataIndex, FET->Props);
					}

					Root->GetView()->SetDirty(true, true);
				}
			}
			Iter.clear();
		}
	}

	for (auto& [k, v] : FileWatchers)
	{
		// or we could do it the right way and update FET to have a list of Roots/seed data
		erase_if(v, [](const unique_ptr<FElementTracker>& t) {
			return t->Root.expired();
			});
	}

	auto End = Time::GetCurrentTimeMillis();
	SDL_Log("Reload took %dms", (int)(End - Start));

	RecalculatePaintOrder(G);

	// todo - we can clean up any stale references if we want, but it's only a little bit optimization
}

void XGUI::GUILoader::LoadView(
	shared_ptr<Element> RootElement,
	const ViewHandle* ParentView,
	const string Filepath,
	sol::table SeedData, // todo - AND the path to recalculate it...
	const string DataIndex,
	sol::table Props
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
	if (ParentView)
	{
		Inherited = ParentView->GetScopeContext();
	}

	auto View = make_shared<ViewHandle>("$" + ScopeName, Inherited);

	if (!KeyHandlerName.empty())
	{
		RootElement->Handlers.bSupportsKeyEvents = true;
		RootElement->Handlers.OnKeyPressed = KeyHandlerName;
	}

	// store reconstruction data for hot reloading
	auto LastWriteTime = filesystem::last_write_time(Filepath);
	Filepaths.insert(Filepath);
	if (auto It = FileWatchers.find(Filepath); It == FileWatchers.end())
	{
		FileWatchers.emplace(Filepath, vector<unique_ptr<FElementTracker>>());
	}
	else
	{
		auto& vec = FileWatchers[Filepath];
		erase_if(vec, [&](const unique_ptr<FElementTracker>& t) {
			return !t->Root.owner_before(RootElement) && !RootElement.owner_before(t->Root);
			});
	}
	FileWatchers[Filepath].push_back(make_unique<FElementTracker>(Filepath, LastWriteTime, SeedData, DataIndex, Props, RootElement));

	// load the controller if it exists
	// and establish a View
	if (!ControllerName.empty())
	{
		auto Asset = LoadAsset(ControllerName);
		if (!Asset)
		{
			throw XGUI::error(format("Missing controller {}", ControllerName));
		}

		// todo@20260710 - get rid of events defined in xml - they're defined using view:on("...", function() end) like before
		// reasoning is you already gotta be in the lua anyway, so why do it in XML too
		// and it makes the reloading so. much. easier.

		string ControllerFilepath = Asset->Filepath;
		View->SetController(FController::Load(ControllerFilepath, View.get(), SeedData, Props));

		auto LastWriteTime = filesystem::last_write_time(ControllerFilepath);
		Filepaths.insert(ControllerFilepath);
		if (auto It = FileWatchers.find(ControllerFilepath); It == FileWatchers.end())
		{
			FileWatchers.emplace(ControllerFilepath, vector<unique_ptr<FElementTracker>>());
		}
		else
		{
			auto& vec = FileWatchers[ControllerFilepath];
			erase_if(vec, [&](const unique_ptr<FElementTracker>& t) {
				return !t->Root.owner_before(RootElement) && !RootElement.owner_before(t->Root);
				});
		}
		FileWatchers[ControllerFilepath].push_back(make_unique<FElementTracker>(Filepath, LastWriteTime, SeedData, DataIndex, Props, RootElement));
	}
	else if (SeedData != sol::lua_nil) // no controller, but has seed data
	{
		View->SetModel(SeedData);
	}

	RootElement->View = move(View); View = nullptr;

	// load the childrens
	for (auto Child : RootNode)
	{
		auto El = AddChildElement(RootElement.get(), Child, "", "", Props);
		if (El)
		{
			RootElement->AddChild(move(El));
		}
	}
}

shared_ptr<Element> XGUI::GUILoader::LoadComponent(Element* Parent, const string& Filepath, const string DataIndex, const string Id, const string ScopePrefix, sol::table Props) const
{
	auto El = make_shared<Element>(Id, make_unique<FWidget>());

	// Data may/may not be specified. we'll add it if it is
	sol::table Data;
	string ChildDataIndex;
	if (!DataIndex.empty())
	{
		if (DataIndex == "{.}")
		{
			ChildDataIndex = ScopePrefix;
		}
		else if (DataIndex.size() > 3)
		{
			ChildDataIndex = DataIndex.substr(1, DataIndex.size() - 2);
		}
		//SDL_Log("setting index to '%s'", ChildDataIndex.c_str());

		// Make sure the parent has data first
		if (Parent->GetView() && !ChildDataIndex.empty())
		{
			sol::table Submodel = Parent->GetView()->FindInModel<sol::table>(ChildDataIndex);
			El->SetDataIndex(ChildDataIndex);
			if (Submodel.valid())
			{
				//SDL_Log("We're officially seated at '%s'", ChildDataIndex.c_str());
				Data = Submodel;
			}
			else
			{
				Data = sol::lua_nil;
			}
		}
	}

	LoadView(El, Parent->GetView(), Filepath, Data, ChildDataIndex, Props);
	El->GetView()->SetDataResolver(Parent->GetView(), ChildDataIndex);
	return El;
}

shared_ptr<Element> GUILoader::AddChildElement(
	Element* Parent,
	pugi::xml_node Node,
	const string IdOverride,
	const string& ScopePrefix,
	sol::table Props) const
{
	if (!Parent || !Node)
	{
		//SDL_Log("Unexpected empty parent or node");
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

		auto El = LoadComponent(Parent, Filepath, DataIndex, Id, ScopePrefix, Props);
		// set up the Super Scope because components don't create their own distinct views
		// we'll tap the attributes ON the <Component> and stuff them into the element
		// which can pull data from the container, so the component looks like it's part of
		// both views
		string SuperScope = "$super";
		El->GetView()->Scopes[SuperScope] = Parent->GetView()->Scopes[AnonymousScope];
		string SizeStr = Node.attribute("size").value();
		string PositionStr = Node.attribute("position").value();
		string VisibleStr = Node.attribute("visible").value();

		if (!SizeStr.empty())
		{
			El->SetSize(Dim(SizeStr));
		}
		if (!PositionStr.empty())
		{
			El->SetPosition(Dim(PositionStr));
		}
		if (!VisibleStr.empty())
		{
			string visibleStr = WithScopePrefix(SuperScope, VisibleStr);
			if (!ContainsBindingExpression(visibleStr))
			{
				El->SetVisible(visibleStr != "false");
			}
			else
			{
				El->SetVisible(ScalarRuntimeBinding<bool>::FromExpression(visibleStr, &FWidget::bVisible));
			}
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
	else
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

		auto Tooltip = LoadComponent(WNode.get(), TooltipFilepath, DataIndex, WNode->GetId() + "#tooltip", ScopePrefix, sol::lua_nil);
		// we don't addChild because we don't want the tooltip actually mounted
		// but it needs a parent to compare its size and position to
		Tooltip->Parent = WNode.get();
		WNode->Tooltip = Tooltip;
		Tooltip->SetPosition(Dim{ 1,0,8,0 });
	}

	for (auto Child : Node)
	{
		string Id = Child.attribute("id").value();
		auto El = AddChildElement(WNodePtr, Child, Id, ScopePrefix, sol::lua_nil);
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
		throw XGUI::error("GridLayout must have exactly 1 child");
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
			else if (DataCollection == "{$.}") // self-referencing collection
			{
				CollectionScopeName = format("$.{}", i);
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
			sol::state_view lua(LuaLoader::Only().GetLuaState());
			sol::table CellProps = lua.create_table_with("index", i);
			auto El = AddChildElement(Parent, Node.first_child(), ChildId, CollectionScopeName, CellProps);
			if (El->DataIndex.empty())
			{
				El->SetDataIndex(CollectionScopeName);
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
		throw XGUI::error(format("String not an int: '{}'", GutterTupleStr.c_str()));
	}
	catch (out_of_range)
	{
		throw XGUI::error(format("String not an int: '{}'", GutterTupleStr.c_str()));
	}
}

// todo - don't make bindings for defaults/statics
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

	if (Node->IsModal() && !Node->GetInputHandlers().OnBlur.has_value())
	{
		//SDL_LogError(0, "A modal exists but has no blur. The modal will block close by esc, which is probably not intentional");
		// Surprisingly, this has its uses, see the kittypacks
	}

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

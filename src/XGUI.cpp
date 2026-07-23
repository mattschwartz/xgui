#include "XGUI.h"
#include "GUILoader.h"
#include "AssetLoader.h"
#include "SceneManager.h"
#include "XScene.h"
#include "Director.h"
#include "LuaLoader.h"

static bool IsInBounds(SDL_Rect Bounds, int x, int y)
{
	return x >= Bounds.x && x < Bounds.x + Bounds.w
		&& y >= Bounds.y && y < Bounds.y + Bounds.h;
}

static vector<shared_ptr<XGUI::Element>> FindTopmostElements(const vector<weak_ptr<XGUI::Element>>& Elements, int X, int Y)
{
	vector<shared_ptr<XGUI::Element>> Candidates;
	for (auto& ElemWeakPtr : Elements)
	{
		if (auto Elem = ElemWeakPtr.lock())
		{
			bool bHit = Elem->SupportsMouseEvents() || Elem->HasTooltip() || Elem->IsModal();
			if (bHit && Elem->IsVisible() && IsInBounds(Elem->GetBounds(), X, Y))
			{
				Candidates.push_back(Elem);
			}
		}
	}
	return Candidates;
}

void XGUI::GUI::HandleFocus(
	const shared_ptr<Element>& Hit,
	const Input& Input)
{
	if (!Input.IsMouseClicked()) return; // no click, no work

	shared_ptr<Element> PrevFocus = FocusedElement.lock();
	shared_ptr<Element> NewFocus = (Hit && Hit->ReceivesFocus()) ? Hit : nullptr;

	if (Input.GetMouse().Button == SDL_BUTTON_RIGHT)
	{
		if (PrevFocus)
		{
			auto& blurred = PrevFocus->GetInputHandlers().OnBlur;
			if (blurred.has_value()) PrevFocus->Exec(blurred.value(), Input.GetMouseBox());
		}
		FocusedElement.reset();
		return;
	}

	// same element, no focus lost
	if (NewFocus == PrevFocus) return;

	// focused element loses focus
	if (PrevFocus)
	{
		auto& blurred = PrevFocus->GetInputHandlers().OnBlur;
		if (blurred.has_value()) PrevFocus->Exec(blurred.value(), Input.GetMouseBox());
	}

	// new focus gains focus
	if (NewFocus)
	{
		auto& focused = NewFocus->GetInputHandlers().OnFocus;
		if (focused.has_value()) NewFocus->Exec(focused.value(), Input.GetMouseBox());
	}

	FocusedElement = NewFocus;
}

void XGUI::GUI::HandleMouse(shared_ptr<Element> Hit, const Input& Input)
{
	HandleFocus(Hit, Input);

	auto tryExec = [&Input](shared_ptr<Element> el, const std::optional<string>& FnName) {
		if (!FnName.has_value()) return;
		el->Exec(FnName.value(), Input.GetMouseBox());
		};

	auto Hovered = HoveredElement.lock();

	if (!Hit)
	{
		if (Hovered)
		{
			tryExec(Hovered, Hovered->GetInputHandlers().OnMouseExited);
			HoveredElement.reset();
		}

		Tooltip.reset();

		return;
	}

	if (Input.IsMouseClicked()) // tired of right click causing clicks
	{
		if (Input.GetMouse().Button == SDL_BUTTON_LEFT)
		{
			tryExec(Hit, Hit->GetInputHandlers().OnMouseClicked);
		}
		else if (Input.GetMouse().Button == SDL_BUTTON_RIGHT)
		{
			SDL_Log("Emitting right-click button function");
		}
		else if (Input.GetMouse().Button == SDL_BUTTON_MIDDLE)
		{
			SDL_Log("Emitting middle-click button function");
		}
	}
	if (Input.MouseMoved())
	{
		if (Hovered != Hit)
		{
			tryExec(Hovered, Hovered ? Hovered->GetInputHandlers().OnMouseExited : std::nullopt);
			tryExec(Hit, Hit->GetInputHandlers().OnMouseEntered);
		}

		if (auto& tt = Hit->Tooltip)
		{
			// re-seat the data
			string& DataIndex = tt->DataIndex;
			if (!DataIndex.empty())
			{
				auto View = Hit->GetView();
				sol::object Tbl = View->FindInModel<sol::object>(DataIndex);

				if (Tbl.valid())
				{
					if (Tbl.get_type() == sol::type::table && !Tbl.as<sol::table>().empty())
					{
						tt->GetView()->SetModel(Tbl.as<sol::table>());
						Tooltip = tt;
					}
					else if (Tbl.get_type() == sol::type::userdata)
					{
						tt->GetView()->SetModel(Tbl.as<sol::userdata>());
						Tooltip = tt;
					}
					else
					{
						Tooltip.reset();
					}
				}
				else
				{
					Tooltip.reset();
				}
			}
			else
			{
				Tooltip = tt;
			}
		}
		else
		{
			Tooltip.reset();
		}

		tryExec(Hit, Hit->GetInputHandlers().OnMouseMoved);
		HoveredElement = Hit;
	}
}

static XGUI::Element* GetNearestParentWithKeyHandler(XGUI::Element* Element)
{
	if (!Element) return nullptr;

	if (Element->GetInputHandlers().bSupportsKeyEvents)
	{
		return Element;
	}
	return GetNearestParentWithKeyHandler(Element->GetParent());
}

XGUI::GUI::~GUI()
{
	sol::state_view lua(LuaLoader::Only().GetLuaState());
	SDL_Log("Collecting garbo");
	lua.collect_gc();
}

void XGUI::GUI::HandleInput(const Input& Input)
{
	// capture input changes and forward to GUI tree
	if (Input.MouseMoved() || Input.IsMouseClicked())
	{
		int MouseX = Input.GetMouse().X;
		int MouseY = Input.GetMouse().Y;

		auto V = FindTopmostElements(ReversePaintOrder, MouseX, MouseY);
		for (auto& E : V)
		{
			HandleMouse(E, Input);
			// whether or not to consume the mouse
			bool bHoveredIntercepted = Input.MouseMoved() && HoveredElement.lock();
			bool bClickReceived = E->GetInputHandlers().OnMouseClicked.has_value() && Input.IsMouseClicked();
			if (E->IsVisible() && (E->ReceivesFocus() || E->IsModal() || E->HasTooltip() || bHoveredIntercepted || bClickReceived))
			{
				break;
			}
		}
		// hovered over nothing that accepts input, means we should lose previous
		if (V.empty())
		{
			if (auto hovered = HoveredElement.lock())
			{
				auto& exited = hovered->GetInputHandlers().OnMouseExited;
				if (exited.has_value())
				{
					hovered->Exec(exited.value());
				}
				HoveredElement.reset();
			}
			Tooltip.reset();
			if (auto focused = FocusedElement.lock())
			{
				if (Input.IsMouseClicked())
				{
					auto& blurred = focused->GetInputHandlers().OnBlur;
					if (blurred.has_value()) focused->Exec(blurred.value(), Input.GetMouseBox());
					FocusedElement.reset();
				}
			}
		}

		sol::state_view lua(LuaLoader::Only().GetLuaState());
		sol::table InputTable = Root->GetView()->FindInModel<sol::table>("$input");
		if (!InputTable.valid())
		{
			Root->GetView()->SetScope("$input", lua.create_table_with(
				"mouseX", Input.GetMouse().X,
				"mouseY", Input.GetMouse().Y));
		}
		else
		{
			InputTable["mouseX"] = MouseX;
			InputTable["mouseY"] = MouseY;
			// surely there's a better, more automatic way
			Root->GetView()->GetScopeContext().at("$input")->ObjectCache.clear();
		}
	}

	// todo - handle TextInput differently?

	// handle key input
	if (auto modal = Modal.lock())
	{
		if (Input.IsBindingPressed(B_UI_BACK))
		{
			auto& blurred = modal->GetInputHandlers().OnBlur;
			if (blurred.has_value()) modal->Exec(blurred.value(), Input.GetMouseBox());
			FocusedElement.reset();
		}
	}
	else if (auto focusedElement = FocusedElement.lock())
	{
		if (Input.IsBindingPressed(B_UI_BACK))
		{
			auto& blurred = focusedElement->GetInputHandlers().OnBlur;
			if (blurred.has_value()) focusedElement->Exec(blurred.value(), Input.GetMouseBox());
			FocusedElement.reset();
		}
		else
		{
			auto NearestParent = GetNearestParentWithKeyHandler(focusedElement.get());
			if (NearestParent)
			{
				auto& pressed = NearestParent->GetInputHandlers().OnKeyPressed;
				if (pressed.has_value())
				{
					NearestParent->Exec(pressed.value(), &Input);
				}
			}
		}
	}
	else // todo - detect key events better
	{
		if (Input.IsBindingPressed(B_UI_BACK))
		{
			SceneManager::Only().TearDownScene();
			return;
		}

		// todo - needs to bubble up through the Views maybe
		auto& pressed = Root->GetInputHandlers().OnKeyPressed;
		if (pressed.has_value())
		{
			// todo - what do we pass? when do we pass? we shouldn't execute lua code every frame??
			Root->Exec(pressed.value(), &Input);
		}
	}
}

static const int SCREEN_WIDTH = 1280;
static const int SCREEN_HEIGHT = 768;

static void GetBiggestSize(XGUI::Element* Node, SDL_Rect& BiggestSoFar)
{
	for (auto& ChildNode : Node->GetChildren())
	{
		SDL_Rect B = ChildNode->GetBounds();
		if (B.x < BiggestSoFar.x) BiggestSoFar.x = B.x;
		if (B.y < BiggestSoFar.y) BiggestSoFar.y = B.y;
		if (B.w > BiggestSoFar.w) BiggestSoFar.w = B.w;
		if (B.h > BiggestSoFar.h) BiggestSoFar.h = B.h;

		GetBiggestSize(ChildNode.get(), BiggestSoFar);
	}
}

void XGUI::GUI::Update(const TickArgs& Args)
{
	// todo - also, don't update runtime bindings
	// except when dirty
	if (Ticker.IsDurationPassed())
	{
		Ticker.Reset();
	}
	else
	{
		return;
	}

	// TODO: limit to x/s updates? once every 30ms? instead of every frame. 
	// maybe some things (more expensive stuff) can skip frames?
	// among other things, process dynamic expressions and update widgets
	Modal.reset(); // it may not be visible any longer
	UpdateNode(Root);
	Root->GetView()->SetDirty(false, false);
	if (auto tt = Tooltip.lock())
	{
		UpdateNode(tt);

		SDL_Rect BoundingBox{ 123456789,123456789,-123456789,-123456789 };

		GetBiggestSize(tt.get(), BoundingBox);

		auto P = tt->GetParent();

		int X, Y;
		if (BoundingBox.x + BoundingBox.w + 16 > SCREEN_WIDTH)
		{
			X = BoundingBox.x - BoundingBox.w - 16;
			if (P) X -= P->GetBounds().w;
		}
		else
		{
			X = tt->GetBounds().x;
		}
		if (BoundingBox.y + BoundingBox.h > SCREEN_HEIGHT && tt->GetParent())
		{
			Y = BoundingBox.y - BoundingBox.h + tt->GetParent()->GetBounds().h;
			if (P) Y -= P->GetBounds().h;;
		}
		else
		{
			Y = tt->GetBounds().y;
		}

		tt->SetBounds(SDL_Rect{
			X, Y,
			BoundingBox.w,
			BoundingBox.h
			});

		for (auto& Child : tt->Children)
		{
			UpdateNode(Child);
		}
	}
}

void XGUI::GUI::Render(const Renderer& Renderer) const
{
	vector<const Element*> Next = { Root.get() };
	shared_ptr<Element> tooltip = Tooltip.lock();
	if (tooltip)
	{
		Next.push_back(tooltip.get());
	}

	for (int Layer = 0; !Next.empty(); ++Layer)
	{
		vector<const Element*> NewNext = Next;
		Next.clear();
		for (auto E : NewNext)
		{
			RenderNode(Renderer, *E, Layer, Next);
		}
	}
}

static void DirtyChildViews(XGUI::ViewHandle* DirtiedParent, shared_ptr<XGUI::Element> Node)
{
	for (auto& Child : Node->GetChildren())
	{
		if (Child->GetView() != DirtiedParent)
		{
			Child->GetView()->SetDirty(true, true);
		}
		DirtyChildViews(DirtiedParent, Child);
	}
	if (Node->HasTooltip())
	{
		DirtyChildViews(DirtiedParent, Node->GetTooltip());
	}
}

void XGUI::GUI::UpdateNode(shared_ptr<Element>& Node)
{
	auto& Widget = Node->GetWidget();
	auto View = Node->GetView();

	// clean the unclean!
	if (View->IsDirty())
	{
		View->Refresh();
		if (View->IsFilthy())
		{
			//SDL_Log("Cleaning up '%s'", Node->GetId().c_str());
			DirtyChildViews(View, Node);
		}
		View->SetDirty(false, false);
	}

	auto Parent = Node->GetParent();
	if (Parent) Node->bAncestorsVisible = Parent->IsVisible();

	Node->ApplyRuntimeBindings();
	
	if (Node->IsVisible())
	{
		if (Node->IsModal())
		{
			Modal = Node;
			FocusedElement = Node;
		}

		// recompute bounds
		if (Parent)
		{
			SDL_Rect ParentBounds = Parent->GetBounds();
			SDL_Rect Bounds = SDL_Rect{
				(int)(ParentBounds.x + ParentBounds.w * Widget.Position.rel1 + Widget.Position.abs1),
				(int)(ParentBounds.y + ParentBounds.h * Widget.Position.rel2 + Widget.Position.abs2),
				(int)(ParentBounds.w * Widget.Size.rel1 + Widget.Size.abs1),
				(int)(ParentBounds.h * Widget.Size.rel2 + Widget.Size.abs2)
			};

			if (!Widget.Text.empty())
			{
				int Width = Widget.Text.length() * Widget.FontSize;
				// todo - this doesn't work for multi-line text
				if (Widget.TextAlign == ETextAlignment::Center)
				{
					Widget.TextOffsX = (int)((Bounds.w - Width) / 2.0);
				}
				else if (Widget.TextAlign == ETextAlignment::Right)
				{
					Widget.TextOffsX = Bounds.w - Width;
				}
				else
				{
					Widget.TextOffsX = 0;
				}
				if (Widget.bWrap && Width > Bounds.w)
				{
					vector<string> Words = UString::Split(Widget.Text, ' ');
					vector<string> Lines;
					string Line;
					int CurrentWidth = 0;
					for (auto& Word : Words)
					{
						int Width = (Word.length() + 1) * Widget.FontSize;
						if (CurrentWidth + Width >= Bounds.w)
						{
							if (!Line.empty()) Lines.push_back(Line);
							Line = Word + " "; // start the new line
							CurrentWidth = Width;
						}
						else
						{
							Line += Word + " ";
							CurrentWidth += Width;
						}
					}
					if (!Line.empty() && Line[0] != ' ') // simple whitespace check..
					{
						Lines.push_back(Line);
					}
					Widget.TextLines = move(Lines);
				}
				else
				{
					Widget.TextLines = { Widget.Text };
				}
			}
			else
			{
				Widget.TextLines.clear();
			}

			Node->SetBounds(Bounds);
		}
	}

	for (auto& ChildNode : Node->Children)
	{
		UpdateNode(ChildNode);
	}
}

void XGUI::GUI::RenderNode(const Renderer& Renderer, const Element& Node, int Layer, vector<const Element*>& Next) const
{
	// later layer, render later
	if (Node.GetLayer() > Layer)
	{
		Next.push_back(&Node);
	}
	else if (Node.GetLayer() == Layer)
	{
		// render the Node
		const FWidget& Child = Node.GetWidget();

		// don't render anything if the node isn't even visible (including childrens)
		if (!Node.IsVisible())
		{
			return;
		}

		SDL_Rect Bounds = Node.GetBounds();

		// not transparent
		if (Child.BackgroundColor.a > 0)
		{
			Renderer.DrawBox(Bounds, true, Child.BackgroundColor);
		}

		if (!Child.Texture.empty())
		{
			Renderer.DrawSpriteTexture(
				Child.Texture,
				Bounds.x, Bounds.y, Bounds.w, Bounds.h);
		}

		if (Child.BorderSize > 0 && Child.BorderColor.a > 0)
		{
			// todo need to render thickness...
			Renderer.DrawBox(Bounds, false, Child.BorderColor);
		}

		if (!Child.TextLines.empty())
		{
			int x = Bounds.x + Child.TextOffsX;
			int y = Bounds.y;
			int LineHeight = Child.FontSize + 6;
			for (auto& Line : Child.TextLines)
			{
				Renderer.DrawText(
					Line,
					x, y,
					Child.FontSize,
					Child.Color);
				y += LineHeight;
			}
		}
	}

	for (auto& ChildNode : Node.GetChildren())
	{
		RenderNode(Renderer, *ChildNode, Layer, Next);
	}
}

XGUI::Element::Element(const string& Id, unique_ptr<FWidget> Widget) :
	Id(Id),
	Layer(1),
	bModal(false),
	Tooltip(),
	bAncestorsVisible(true),
	Parent(nullptr),
	Children(),
	Bounds({ 0, 0, 0, 0 }),
	Widget(move(Widget)),
	Handlers(),

	bVisible(true),
	bWrap(true),
	BorderSize(0),
	FontSize(14),
	Texture(""),
	Text(""),
	BackgroundColor(XGUI::Color{ 0, 0, 0, 0 }),
	Color(XGUI::Color{ 0, 0, 0, 0 }),
	BorderColor(XGUI::Color{ 0, 0, 0, 0 }),
	Position(Dim{ 0,0,0,0 }),
	Size(Dim{ 1,1,0,0 }),
	TextAlign(ETextAlignment::Left)
{
	auto& Debug = Director::Only().GetDebug();
	++Debug.NumWidgetsThatExist;
}

XGUI::Element::~Element()
{
	auto& Debug = Director::Only().GetDebug();
	--Debug.NumWidgetsThatExist;
}

void XGUI::Element::AddChild(shared_ptr<Element> Child)
{
	if (Child->Parent)
	{
		SDL_LogError(0, "Child is already parented and re-parenting is not yet implemented");
		return;
	}
	Child->Parent = this;
	Children.push_back(move(Child));
}

void XGUI::Element::ApplyRuntimeBindings()
{
	if (!Widget) return;

	const ViewHandle* View = GetView();
	if (!View) return; // how could this happen to me

	const auto& Context = View->GetScopeContext();

	auto ApplyOne = [&]<typename T>(const variant<T, unique_ptr<IRuntimeBinding>>&Bindable, T FWidget:: * Member)
	{
		if (const auto* Binding = get_if<unique_ptr<IRuntimeBinding>>(&Bindable))
		{
			if (*Binding) (*Binding)->Apply(Context, *Widget);
		}
		else
		{
			(*Widget).*Member = get<T>(Bindable);
		}
	};

	auto ApplyColor = [&](const variant<XGUI::Color, unique_ptr<IRuntimeBinding>>& Bindable, SDL_Color FWidget::* Member) {
		if (const auto* Binding = get_if<unique_ptr<IRuntimeBinding>>(&Bindable))
		{
			if (*Binding) (*Binding)->Apply(Context, *Widget);
		}
		else
		{
			XGUI::Color color = get<XGUI::Color>(Bindable);
			(*Widget).*Member = color.ToColor();
		}
		};

	ApplyOne(bVisible, &FWidget::bVisible);
	ApplyOne(bWrap, &FWidget::bWrap);
	ApplyOne(BorderSize, &FWidget::BorderSize);
	ApplyOne(FontSize, &FWidget::FontSize);
	ApplyOne(Texture, &FWidget::Texture);
	ApplyOne(Text, &FWidget::Text);
	ApplyColor(BackgroundColor, &FWidget::BackgroundColor);
	ApplyColor(Color, &FWidget::Color);
	ApplyColor(BorderColor, &FWidget::BorderColor);
	ApplyOne(Position, &FWidget::Position);
	ApplyOne(Size, &FWidget::Size);

	Widget->TextAlign = TextAlign;
}

void XGUI::RegisterLib(sol::state_view& lua)
{
	auto CreateScreen = [](const string& ScriptName, sol::table Props) {
		const auto Asset = LoadAsset(ScriptName);
		if (!Asset) throw sol::error(format("Script '{}' not found", ScriptName));

		unique_ptr<XGUI::GUILoader> Loader = make_unique<XGUI::GUILoader>(Asset->Filepath);
		unique_ptr<XGUI::GUI> G;
		try
		{
			G = Loader->CreateGUI(Props);
		}
		catch (XGUI::error e)
		{
			throw sol::error(format("Failed to load Script '{}': '{}'", ScriptName, e.what()));
		}

		if (!G) throw sol::error(format("Failed to load Script '{}'", ScriptName));

		// load GUI into scene
		auto Scene = make_shared<XScene>(move(Loader), move(G));
		SceneManager::Only().OpenWindow(Scene, Scene);
		};

	lua["CreateScreen"] = sol::overload(
		[&](const string& ScriptName) { CreateScreen(ScriptName, sol::lua_nil); },
		[&](const string& ScriptName, sol::table Props) { CreateScreen(ScriptName, Props); }
	);
	lua["CloseScreen"] = []() {
		SceneManager::Only().TearDownScene();
		};

	lua.new_usertype<ViewHandle>("View",
		"setModel", [](ViewHandle* Self, sol::optional<sol::table> Model) {
			if (!Self) throw sol::error("Invalid self");
			Self->SetModel(Model);
			Self->SetDirty(true, true);
		},
		"getModel", &ViewHandle::GetModel,
		"getScope", [](ViewHandle* Self, const string& ScopeName) -> sol::table {
			if (!Self) throw sol::error("Invalid self");
			auto& Scopes = Self->GetScopeContext();
			if (Scopes.find(ScopeName) == Scopes.end())
			{
				return sol::lua_nil; // no scope exists
			}
			else
			{
				return Scopes.at(ScopeName)->Model;
			}
		},
		"patch", [](ViewHandle* Self, sol::table Overrides) {
			if (!Self) throw sol::error("Invalid self");

			// merge tables
			bool bFullRefresh = false;
			sol::optional<sol::table> Model = Self->GetModel();
			if (Model.has_value() && Model.value().valid())
			{
				for (auto& [key, value] : Overrides)
				{
					if (value.get_type() == sol::type::table || value.get_type() == sol::type::userdata)
					{
						bFullRefresh = true;
					}
					Model.value()[key] = value;
				}
			}
			// clear caches
			Self->SetDirty(true, bFullRefresh); // this feels hacky, but it optimizes a little...
		},
		"registerEvent", &ViewHandle::RegisterEvent,
		"broadcast", &ViewHandle::Broadcast);

	lua.new_usertype<Element>("Element",
		// putting a readonly property on it forces sol to do __index lookups apparently
		"getData", [](Element* Self) -> sol::optional<sol::table> {
			if (!Self || !Self->GetView()) throw sol::error("Invalid self");
			if (Self->GetDataIndex().empty()) return Self->GetView()->GetModel(); // todo - unless this starts getting funky...

			string DataIndex = Self->GetDataIndex();
			//SDL_Log("Returning for index '%s'", DataIndex.c_str());
			sol::object Tbl = Self->GetView()->FindInModel<sol::object>(DataIndex);

			if (Tbl.valid())
			{
				if (Tbl.get_type() == sol::type::table)
				{
					return Tbl.as<sol::table>();
				}
				else if (Tbl.get_type() == sol::type::userdata)
				{
					return Tbl.as<sol::userdata>();
				}
			}

			return sol::nullopt;
		},
		"setVisible", [](Element* Self, bool Visible) {
			if (Self) Self->SetVisible(Visible);
		},
		"setText", [](Element* Self, const string& Text) {
			if (Self) Self->SetText(Text);
		},
		"setTexture", [](Element* Self, const string& Texture) {
			if (Self) Self->SetTexture(Texture);
		},
		"setBackgroundColor", [](Element* Self, Color bg) {
			if (Self) Self->SetBackgroundColor(bg);
		},
		"setBorderColor", [](Element* Self, Color borderColor) {
			if (Self) Self->SetBorderColor(borderColor);
		},
		"setColor", [](Element* Self, Color color) {
			if (Self) Self->SetColor(color);
		});
}


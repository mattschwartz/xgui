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
	if (Input.GetMouse().Button != SDL_BUTTON_LEFT) return; // ignore non-left clicks for focus gains

	shared_ptr<Element> PrevFocus = FocusedElement.lock();
	shared_ptr<Element> NewFocus = (Hit && Hit->ReceivesFocus()) ? Hit : nullptr;

	// same element, no focus lost
	if (NewFocus == PrevFocus) return;

	// focused element loses focus
	if (PrevFocus)
	{
		auto& blurred = PrevFocus->GetInputHandlers().OnBlur;
		if (blurred.has_value()) PrevFocus->Exec(blurred.value(), Input.GetMouse());
	}

	// new focus gains focus
	if (NewFocus)
	{
		auto& focused = NewFocus->GetInputHandlers().OnFocus;
		if (focused.has_value()) NewFocus->Exec(focused.value(), Input.GetMouse());
	}

	FocusedElement = NewFocus;
}

void XGUI::GUI::HandleMouse(shared_ptr<Element> Hit, const Input& Input)
{
	HandleFocus(Hit, Input);

	auto tryExec = [&Input](shared_ptr<Element> el, const std::optional<string>& FnName) {
		if (!FnName.has_value()) return;
		el->Exec(FnName.value(), Input.GetMouse());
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

	if (Input.IsMouseClicked())
	{
		tryExec(Hit, Hit->GetInputHandlers().OnMouseClicked);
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
			// re-seat the model
			string& ModelIndex = tt->ModelIndex;
			if (!ModelIndex.empty())
			{
				auto View = Hit->GetView();
				sol::table Model = View->FindInModel<sol::table>(ModelIndex);
				tt->GetView()->SetModel(Model);

				if (Model.valid() && !Model.empty())
				{
					Tooltip = tt;
				}
				else
				{
					auto UserDataOpt = View->FindInModel<sol::optional<sol::userdata>>(ModelIndex);
					if (UserDataOpt.has_value())
					{
						tt->GetView()->SetModel(*UserDataOpt);
						Tooltip = tt;
					}
					else
					{
						Tooltip.reset();
					}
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
			bool bClickReceived = E->GetInputHandlers().OnMouseClicked.has_value() && Input.IsMouseClicked();
			if (E->ReceivesFocus() || E->IsModal() || E->HasTooltip() || bClickReceived)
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
					if (blurred.has_value()) focused->Exec(blurred.value(), Input.GetMouse());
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
			InputTable["mouseX"] = Input.GetMouse().X;
			InputTable["mouseY"] = Input.GetMouse().Y;
		}
	}

	// handle key input
	if (auto focusedElement = FocusedElement.lock())
	{
		auto NearestParent = GetNearestParentWithKeyHandler(focusedElement.get());
		if (NearestParent)
		{
			auto& pressed = NearestParent->GetInputHandlers().OnKeyPressed;
			if (pressed.has_value())
			{
				NearestParent->Exec(pressed.value(), "some key events");
			}
		}
	}
	else
	{
		if (Input.IsBindingPressed(B_UI_BACK))
		{
			SceneManager::Only().TearDownScene();
			return;
		}

		auto& pressed = Root->GetInputHandlers().OnKeyPressed;
		if (pressed.has_value())
		{
			Root->Exec(pressed.value(), &Input);
		}
	}
}

void XGUI::GUI::Update(const TickArgs& Args)
{
	UpdateNode(*Root);
	if (auto tt = Tooltip.lock())
	{
		UpdateNode(*tt);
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

	for (int Layer = 1; !Next.empty(); ++Layer)
	{
		vector<const Element*> NewNext = Next;
		Next.clear();
		for (auto E : NewNext)
		{
			RenderNode(Renderer, *E, Layer, Next);
		}
	}
}

void XGUI::GUI::UpdateNode(Element& Node)
{
	auto& Widget = Node.GetWidget();

	Node.ApplyRuntimeBindings();
	// recompute bounds
	if (auto P = Node.GetParent())
	{
		SDL_Rect ParentBounds = P->GetBounds();
		SDL_Rect Bounds = SDL_Rect{
			(int) (ParentBounds.x + ParentBounds.w * Widget.Position.rel1 + Widget.Position.abs1),
			(int) (ParentBounds.y + ParentBounds.h * Widget.Position.rel2 + Widget.Position.abs2),
			(int) (ParentBounds.w * Widget.Size.rel1 + Widget.Size.abs1),
			(int) (ParentBounds.h * Widget.Size.rel2 + Widget.Size.abs2)
		};

		if (!Widget.Text.empty())
		{
			int Width = Widget.Text.length() * Widget.FontSize;
			// todo - this doesn't work for multi-line text
			if (Widget.TextAlign == ETextAlignment::Center)
			{
				Widget.TextOffsX = (int) ((Bounds.w - Width) / 2.0);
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

		Node.SetBounds(Bounds);
		Node.bAncestorsVisible = P->IsVisible();
	}

	for (auto& ChildNode : Node.GetChildren())
	{
		UpdateNode(*ChildNode);
	}
}

void XGUI::GUI::RenderNode(const Renderer& Renderer, const Element& Node, int Layer, vector<const Element*>& Next) const
{
	// later layer, render later
	if (Node.GetLayer() > Layer)
	{
		Next.push_back(&Node);
	}
	else
	{
		// render the Node
		const FWidget& Child = Node.GetWidget();

		// don't render anything if the node isn't even visible (including childrens)
		if (!Child.bVisible)
		{
			return;
		}

		SDL_Rect Bounds = Node.GetBounds();

		// not transparent
		if (Child.BackgroundColor.a > 0)
		{
			Renderer.DrawBox(Bounds, true, Child.BackgroundColor.ToColor());
		}
		if (Child.BorderSize > 0 && Child.BorderColor.a > 0)
		{
			// todo need to render thickness...
			Renderer.DrawBox(Bounds, false, Child.BorderColor.ToColor());
		}

		if (!Child.Texture.empty())
		{
			Renderer.DrawSpriteTexture(
				Child.Texture,
				Bounds.x, Bounds.y, Bounds.w, Bounds.h);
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
					Child.Color.ToColor());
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

	ApplyOne(bVisible, &FWidget::bVisible);
	ApplyOne(bWrap, &FWidget::bWrap);
	ApplyOne(BorderSize, &FWidget::BorderSize);
	ApplyOne(FontSize, &FWidget::FontSize);
	ApplyOne(Texture, &FWidget::Texture);
	ApplyOne(Text, &FWidget::Text);
	ApplyOne(BackgroundColor, &FWidget::BackgroundColor);
	ApplyOne(Color, &FWidget::Color);
	ApplyOne(BorderColor, &FWidget::BorderColor);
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
		"setModel", &ViewHandle::SetModel,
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
		"getState", & ViewHandle::GetState,
		"setState", [](ViewHandle* Self, sol::table Overrides) {
			if (!Self) throw sol::error("Invalid self");

			// merge tables
			sol::table State = Self->GetState();
			for (auto& [key, value] : Overrides)
			{
				State[key] = value;
			}
		},
		"broadcast", &ViewHandle::Broadcast);

	lua.new_usertype<Element>("Element",
		"data", sol::readonly_property([](Element* Self) -> sol::optional<sol::table> {
			if (!Self || !Self->GetView()) throw sol::error("Invalid self");
			if (Self->GetModelIndex().empty()) return Self->GetView()->GetModel(); // todo - unless this starts getting funky...

			string ModelIndex = Self->GetModelIndex();
			sol::table Tbl = Self->GetView()->FindInModel<sol::table>(ModelIndex);
			if (Tbl.valid() && !Tbl.empty())
			{
				return Tbl;
			}
			else
			{
				try
				{
					return Self->GetView()->FindInModel<sol::optional<sol::userdata>>(ModelIndex);
				}
				catch (const sol::error& e)
				{
					return sol::nullopt;
				}
			}
			}),
		"setVisible", [](Element* Self, bool Visible) {
			if (Self) Self->SetVisible(Visible);
		},
		"setText", [](Element* Self, string Text) {
			if (Self) Self->SetText(Text);
		},
		"setTexture", [](Element* Self, string Texture) {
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


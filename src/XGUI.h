#pragma once

#include "Prelude.h"
#include "pugixml.hpp"
#include "Input.h"
#include "Renderer.h"
#include "TickArgs.h"
#include "XGUITypes.h"
#include "XGUIRuntimeBinding.h"
#include "UpdateDelayTicker.h"

namespace XGUI
{
	void RegisterLib(sol::state_view&);

	struct FInputHandlers
	{
		bool bSupportsMouseEvents;
		bool bSupportsKeyEvents;
		bool bReceivesFocus;
		std::optional<string> OnMouseMoved;
		std::optional<string> OnMouseEntered;
		std::optional<string> OnMouseExited;
		std::optional<string> OnMouseClicked;
		std::optional<string> OnKeyPressed;
		std::optional<string> OnFocus;
		std::optional<string> OnBlur;

		FInputHandlers() :
			bSupportsMouseEvents(false),
			bSupportsKeyEvents(false),
			bReceivesFocus(false),
			OnMouseMoved(),
			OnMouseEntered(),
			OnMouseExited(),
			OnMouseClicked(),
			OnKeyPressed(),
			OnFocus(),
			OnBlur()
		{
		}

		FInputHandlers(
			std::optional<string> OnMouseMoved,
			std::optional<string> OnMouseEntered,
			std::optional<string> OnMouseExited,
			std::optional<string> OnMouseClicked,
			std::optional<string> OnKeyPressed,
			std::optional<string> OnFocus,
			std::optional<string> OnBlur
		) :
			OnMouseMoved(OnMouseMoved),
			OnMouseEntered(OnMouseEntered),
			OnMouseExited(OnMouseExited),
			OnMouseClicked(OnMouseClicked),
			OnKeyPressed(OnKeyPressed),
			OnFocus(OnFocus),
			OnBlur(OnBlur)
		{
			bSupportsMouseEvents = OnMouseMoved.has_value()
				|| OnMouseEntered.has_value()
				|| OnMouseExited.has_value()
				|| OnMouseClicked.has_value();
			bSupportsKeyEvents = OnKeyPressed.has_value();
			bReceivesFocus = bSupportsKeyEvents
				|| OnFocus.has_value()
				|| OnBlur.has_value();
		}
	};

	/// <summary>
	/// Node in the render tree that contains 
	/// and manipulates render data about a widget
	/// </summary>
	class Element
	{
	public:
		Element(const string& Id, unique_ptr<FWidget> Widget);
		~Element();

		Element(const Element&) = delete; // no copy ctor
		Element& operator=(const Element&) = delete; // no copy assign
		Element(Element&&) = delete; // no move ctor
		Element& operator=(Element&&) = delete; // no move assign

		const string& GetId() const { return Id; }
		FWidget& GetWidget() const { return *Widget; }

		ViewHandle* GetView() const { return View.get(); }

		// dynamic elements'
		using BindableBool = variant<bool, unique_ptr<IRuntimeBinding>>;
		using BindableInt = variant<int, unique_ptr<IRuntimeBinding>>;
		using BindableString = variant<string, unique_ptr<IRuntimeBinding>>;
		using BindableColor = variant<Color, unique_ptr<IRuntimeBinding>>;
		using BindableDim = variant<Dim, unique_ptr<IRuntimeBinding>>;

	private:
		string DataIndex;
		BindableBool bVisible;
		BindableBool bWrap;
		BindableInt BorderSize;
		BindableInt FontSize;
		BindableString Texture;
		BindableString Text;
		BindableColor BackgroundColor;
		BindableColor Color;
		BindableColor BorderColor;
		BindableDim Position;
		BindableDim Size;
		ETextAlignment TextAlign;

	public:
		string GetDataIndex() const { return this->DataIndex; }
		void SetDataIndex(const string& DataIndex) { this->DataIndex = DataIndex; }

		void SetVisible(BindableBool Visible) { this->bVisible = move(Visible); }
		void SetTexture(BindableString Texture) { this->Texture = move(Texture); }
		void SetFontSize(BindableInt FontSize) { this->FontSize = move(FontSize); }
		void SetText(BindableString Text) { this->Text = move(Text); }
		void SetWrap(BindableBool Wrap) { this->bWrap = move(Wrap); }

		void SetBackgroundColor(BindableColor BackgroundColor) { this->BackgroundColor = move(BackgroundColor); }
		void SetColor(BindableColor Color) { this->Color = move(Color); }
		void SetBorderColor(BindableColor BorderColor) { this->BorderColor = move(BorderColor); }

		void SetBorderSize(BindableInt BorderSize) { this->BorderSize = move(BorderSize); }

		void SetPosition(BindableDim Position) { this->Position = move(Position); }
		void SetSize(BindableDim Size) { this->Size = move(Size); }

		void SetTextAlign(ETextAlignment TextAlign) { this->TextAlign = TextAlign; }
		// end

		int GetLayer() const { return Layer; }
		void SetLayer(int Layer) { this->Layer = Layer; }

		bool IsVisible() const { return Widget->bVisible && bAncestorsVisible; }

		const SDL_Rect& GetBounds() const { return Bounds; }
		void SetBounds(SDL_Rect Bounds) { this->Bounds = move(Bounds); }

		Element* GetParent() const { return Parent; }
		void AddChild(shared_ptr<Element> Child);
		const vector<shared_ptr<Element>>& GetChildren() const& { return Children; }
		const vector<shared_ptr<Element>> GetChildren() && = delete; // does Element(Element&&) = delete; make this obseolte?

		void ApplyRuntimeBindings();

		void SetInputHandlers(FInputHandlers Handlers) { this->Handlers = move(Handlers); }
		const FInputHandlers& GetInputHandlers() const { return Handlers; }

		void SetModal(bool Modal) { bModal = Modal; }
		bool IsModal() const { return bModal; }

		bool HasTooltip() const { return Tooltip.get(); }
		shared_ptr<Element> GetTooltip() { return Tooltip; }

		bool SupportsMouseEvents() const { return Handlers.bSupportsMouseEvents; }
		bool SupportsKeyEvents() const { return Handlers.bSupportsKeyEvents; }
		bool ReceivesFocus() const { return bModal || Handlers.bReceivesFocus; }

		template <typename... Args>
		sol::object Exec(const string& FnName, Args&&... args) const
		{
			// Doesn't have a (valid) controller attached, ignore
			if (!View->GetController()) return sol::lua_nil;
			if (!View->GetController()->Controller.valid() || !View->GetController()->Controller[FnName].valid()) return sol::lua_nil;

			if (View->GetController()->Controller[FnName].get_type() != sol::type::function)
			{
				SDL_LogError(0, "Could not execute '%s' as it was not a function", FnName.c_str());
				return sol::lua_nil;
			}

			sol::protected_function Fn = View->GetController()->Controller[FnName];
			if (!Fn.valid())
			{
				SDL_LogError(0, "Fn '%s' is no longer valid", FnName.c_str());
				return sol::lua_nil;
			}

			if (!LSelf.valid()) LSelf = sol::make_object(Fn.lua_state(), this);

			sol::protected_function_result Result = Fn(LSelf);
			if (!Result.valid())
			{
				if (Result.get_type() == sol::type::string)
				{
					sol::error e = Result;
					SDL_LogError(0, "Failed to exec '%s': %s", FnName.c_str(), e.what());
				}
				else
				{
					SDL_LogError(0, "Failed to exec: '%s': unknown", FnName.c_str());
				}
				return sol::lua_nil;
			}
			return Result;
		}

		friend class GUI;
		friend class GUILoader;

	private:
		string Id;
		int Layer;
		bool bModal;
		shared_ptr<Element> Tooltip;
		bool bAncestorsVisible;
		mutable sol::object LSelf;

		unique_ptr<FWidget> Widget;
		Element* Parent;
		vector<shared_ptr<Element>> Children;

		SDL_Rect Bounds; // computed and cached here

		/// <summary>
		/// A View declares a scope (data closure, or anonymous) 
		/// and optinoally some behavior (controller). The View
		/// is used to apply updates to a Widget dynamically at
		/// runtime when the game updates.
		/// 
		/// the presence of a View is essentially "opening a scope"
		/// for itself and its children. The GUI will cascade
		/// and merge Views down the ancestry
		/// </summary>
		shared_ptr<ViewHandle> View;

		/// <summary>
		/// Input event handler handle
		/// </summary>
		FInputHandlers Handlers;
	};

	class GUI
	{
	public:
		GUI() : Root(make_shared<Element>("root", make_unique<FWidget>())), Ticker(15) {}
		~GUI();

		Element* GetRoot() const { return Root.get(); }

		void HandleInput(const Input& Input);
		void Update(const TickArgs& Args);
		void Render(const Renderer& Renderer) const;

		friend class GUILoader;

	private:
		UpdateDelayTicker Ticker;
		shared_ptr<Element> Root;
		/// <summary>
		/// for mouse hit detection
		/// </summary>
		vector<weak_ptr<Element>> ReversePaintOrder;
		/// <summary>
		/// the element which currently has focus
		/// </summary>
		weak_ptr<Element> FocusedElement;
		/// <summary>
		/// the element most recently entered
		/// </summary>
		weak_ptr<Element> HoveredElement;
		/// <summary>
		/// The constructed Tooltip widget to render on top
		/// </summary>
		weak_ptr<Element> Tooltip;
		/// <summary>
		/// The open modal, or null if there isn't a modal visible
		/// </summary>
		weak_ptr<Element> Modal;

		void HandleMouse(shared_ptr<Element> Element, const Input& Input);
		void HandleFocus(const shared_ptr<Element>& Hit, const Input& Input);

		void UpdateNode(shared_ptr<Element>& Node);
		void RenderNode(const Renderer& Renderer, const Element& Node, int Layer, vector<const Element*>& Next) const;
	};
}


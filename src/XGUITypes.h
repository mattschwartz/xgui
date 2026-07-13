#pragma once

#include "Prelude.h"
#include <sol/sol.hpp>

class Subscription;

namespace XGUI
{
	struct error : public std::exception
	{
		explicit error(const char* msg) : msg(msg ? msg : "") {}
		explicit error(const string& msg) : msg(msg) {}
		const char* what() const noexcept override { return msg.c_str(); }

	private:
		string msg;
	};

	/// <summary>
	/// describes dimensional data in terms of absolute
	/// and relative values. Used for size/position mostly
	/// </summary>
	struct Dim
	{
		double rel1, rel2;
		int abs1, abs2;
		Dim() : rel1(), rel2(), abs1(), abs2() {}
		Dim(double rel1, double rel2, int abs1, int abs2) :
			rel1(rel1), rel2(rel2),
			abs1(abs1), abs2(abs2)
		{
		}
		Dim(const string& DimStr);
	};

	struct Color
	{
		unsigned char r, g, b, a;
		Color() : r(), g(), b(), a() {}
		Color(unsigned char r, unsigned char g, unsigned char b, unsigned char a) : r(r), g(g), b(b), a(a) {}
		Color(const string& ColorStr);
		SDL_Color ToColor() const noexcept
		{
			return { r,g,b,a };
		}
	};

	enum class ETextAlignment { Left, Center, Right };

	/// <summary>
	/// describes how to render a visual element
	/// </summary>
	struct FWidget
	{
		Color BackgroundColor;
		Color BorderColor;
		int BorderSize;
		Color Color;

		Dim Position;
		Dim Size;
		string Texture;

		string Text;
		vector<string> TextLines; // for wrapping, mainly
		int TextOffsX; // for center/right alignment
		int FontSize;
		bool bWrap;
		ETextAlignment TextAlign;

		bool bVisible;

		FWidget() :
			bVisible(true),
			BackgroundColor({ 0,0,0,0 }),
			BorderColor({ 0,0,0,0 }),
			Color({ 0,0,0,0 }),
			BorderSize(0),
			Position({ 0,0,0,0 }),
			Size({ 1,1,0,0 }),
			Texture(""),
			Text(""),
			TextLines(),
			TextOffsX(0),
			FontSize(0),
			bWrap(false),
			TextAlign(ETextAlignment::Left)
		{
		}
	};

	/// <summary>
	/// A Scope is a closure around a mounted tree, which
	/// can be the scene root or a subtree. Scopes are
	/// inherited, not mutually exclusive. Parent Scopes merge
	/// with descendent Views.
	/// </summary>
	struct FScope
	{
		string ScopeName;
		sol::table Model;
		std::unordered_map<string, sol::optional<sol::table>> UserdataCache; // view:setModel({}) cascades and clears caches? getModel also clears cache cuz getModel means the subvalues might also get changed??
		std::unordered_map<string, sol::object> ObjectCache;
	};

	struct FScopeLookup
	{
		string ScopeName;
		vector<string> AccessPath;

		template <typename T>
		T Find(FScope& Scope)
		{
			sol::object Res = Scope.Model;
			size_t i = 0;
			string FullKey = Scope.ScopeName;
			for (; i < AccessPath.size() && Res.is<sol::table>(); ++i)
			{
				const string& P = AccessPath[i];
				FullKey += "." + P;
				const bool bLeaf = (i == AccessPath.size() - 1);

				if (Res.get_type() == sol::type::userdata || Res.get_type() == sol::type::table)
				{
					auto It = Scope.UserdataCache.find(FullKey);
					if (It != Scope.UserdataCache.end())
					{
						if (It->second.has_value())
						{
							Res = It->second.value();
							continue;
						}
						else
						{
							break;
						}
					}
					if (UString::IsInt(P))
					{
						Res = Res.as<sol::table>()[stoi(P)];
					}
					else
					{
						Res = Res.as<sol::table>()[P];
					}
					if (bLeaf)
					{
						if (Res.get_type() == sol::type::userdata)
						{
							Scope.UserdataCache.emplace(FullKey, Res);
						}
					}
					else if (Res.get_type() != sol::type::lua_nil)
					{
						Scope.UserdataCache.emplace(FullKey, Res);
					}

					continue;
				}

				if (UString::IsInt(P))
				{
					Res = Res.as<sol::table>()[stoi(P)];
				}
				else
				{
					Res = Res.as<sol::table>()[P];
				}
			}
			// either we didn't fully find what we were looking for (path realized)
			// or we hit a dead-end before we got there
			if (!Res.valid() || i != AccessPath.size())
			{
				return T();
			}

			if constexpr (std::is_same_v<T, std::string>)
			{
				string Result;
				switch (Res.get_type())
				{
				case sol::type::number:
					Result = format("{}", Res.as<double>());
					break;

				case sol::type::boolean:
					Result = format("{}", Res.as<bool>());
					break;

				case sol::type::string:
					Result = Res.as<string>();
					break;

				case sol::type::table:
					SDL_LogError(0, "Cannot concat table");
					Result = string();
					break;

				case sol::type::function:
					SDL_LogError(0, "Cannot concat function");
					Result = string();
					break;

				case sol::type::lua_nil:
				case sol::type::none:
					Result = string(); // technically true
					break;

				default:
					SDL_LogError(0, "Unexpected type for string interpolation");
					return string();
				}

				return Result;
			}
			else if (Res.is<T>())
			{
				return Res.as<T>();
			}
			else if constexpr (std::is_same_v<T, sol::optional<sol::userdata>>)
			{
				return T();
			}
			else
			{
				SDL_LogError(0, "Res is not a %s!", typeid(T).name());
				return T();
			}
		}

		/// <summary>
		/// Returns a lookup object based on the given scoped access path
		/// eg $.creature.name turns into
		/// Scope = '$'
		/// Path = 'creature.name'
		/// </summary>
		/// <param name="ScopeAccessPath"></param>
		/// <returns></returns>
		static FScopeLookup FromString(const string& ScopedAccessPath)
		{
			vector<string> Parts = UString::Split(ScopedAccessPath, '.');

			if (Parts.empty())
			{
				throw XGUI::error(format("Invalid ScopedAccessPath provided: '{}'", ScopedAccessPath));
			}
			if (Parts.size() == 1)
			{
				return FScopeLookup{ Parts[0], vector<string>() };
			}

			string Scope = Parts[0]; // includes the $
			vector<string> Path(Parts.begin() + 1, Parts.end());
			return FScopeLookup{ Scope, Path };
		}
	};

	struct FController
	{
		string Filepath;
		sol::protected_function Factory;
		sol::table Controller;
		// do some re-seating logic here?
		void Refresh(class ViewHandle* View, sol::optional<sol::table> Data);
		static unique_ptr<FController> Load(const string& ControllerFilepath, class ViewHandle* View, sol::table Data);
	};

	const inline string AnonymousScope = "$";

	class ViewHandle
	{
	public:
		using ScopeContext = unordered_map<string, shared_ptr<FScope>>;

		ViewHandle(const string& ScopeName, sol::table ScopeData);
		ViewHandle(const string& ScopeName, const ScopeContext& Inherited);

		ViewHandle(const ViewHandle&) = delete;
		ViewHandle& operator=(const ViewHandle&) = delete;

		const ScopeContext& GetScopeContext() const { return Scopes; }

		/// <summary>
		/// Given a fully-qualified path, eg $.creatures.1.name, locate
		/// the object
		/// </summary>
		/// <typeparam name="T">the type to find</typeparam>
		/// <param name="ScopedAccessPath">the fully qualified path</param>
		/// <returns>the result as a T or default T()</returns>
		template <typename T>
		T FindInModel(const string& ScopedAccessPath)
		{
			auto Lookup = FScopeLookup::FromString(ScopedAccessPath);
			auto It = Scopes.find(Lookup.ScopeName);
			if (It == Scopes.end())
			{
				SDL_LogError(0, "No such scope: '%s'. Returning default", ScopedAccessPath.c_str());
				return T();
			}

			shared_ptr<FScope> Scope = It->second;
			return Lookup.Find<T>(*Scope);
		}

		sol::table GetModel() const { return Self->Model; }
		void SetModel(sol::optional<sol::table> Model)
		{
			if (Model.has_value())
			{
				Self->Model = move(Model.value());
			}
			else
			{
				Self->Model.reset();
			}
		}
		void SetScope(const string& ScopeName, sol::table Model)
		{
			if (Scopes.find(ScopeName) == Scopes.end())
			{
				Scopes[ScopeName] = make_shared<FScope>(ScopeName, Model);
			}
			else
			{
				Scopes[ScopeName]->Model = Model;
			}
		}

		void RegisterEvent(const string& Topic, sol::protected_function Callback);
		void Broadcast(const string& Topic, sol::object Message);

		FController* GetController() const { return Controller.get(); }
		void SetController(unique_ptr<FController> Controller) { this->Controller = move(Controller); }

		void SetDataResolver(ViewHandle* View, string DataIndex)
		{
			DataResolver = make_pair(View, DataIndex);
		}

		/// <summary>
		/// when a view's data changes, that needs to make other views update
		/// which needs to update controllers too
		/// </summary>
		void Refresh();

		void SetDirty(bool Dirty, bool Filthy) noexcept { bDirty = Dirty; bFilthy = Filthy; }
		bool IsDirty() const noexcept { return bDirty; }
		bool IsFilthy() const noexcept { return bFilthy; }

		friend class GUI;

	private:
		/// <summary>
		/// used to figure out how to reseat the data
		/// </summary>
		pair<ViewHandle*, string> DataResolver;
		shared_ptr<FScope> Self;
		/// <summary>
		/// Computed map of scope from this View and all ancestors
		/// </summary>
		ScopeContext Scopes;
		bool bDirty;
		bool bFilthy;

		unique_ptr<FController> Controller;
		vector<shared_ptr<Subscription>> Subscriptions;

		ViewHandle() = default;
	};

	// =====================================
	// ========= SOL BINDING STUFF =========
	// =====================================

	/// <summary>
	/// Converts a Dim to a table
	/// </summary>
	/// <param name="L">the lua state</param>
	/// <param name="Dim">the C++ Dim object</param>
	/// <returns>num values pushed onto the lua stack</returns>
	inline int sol_lua_push(sol::types<Dim>, lua_State* L, const Dim& Dim)
	{
		sol::state_view lua(L);
		sol::table DimTable = lua.create_table(4, 0);
		DimTable.add(Dim.rel1);
		DimTable.add(Dim.rel2);
		DimTable.add(Dim.abs1);
		DimTable.add(Dim.abs2);

		return sol::stack::push(L, DimTable);
	}

	/// <summary>
	/// Returns true if given table looks like a Dim.
	/// 
	/// note - never push or pop inside a `check`, checks must be
	/// non-mutating and stack-neutral
	/// </summary>
	/// <typeparam name="Handler"></typeparam>
	/// <param name="L">the lua state</param>
	/// <param name="index">position on the stack</param>
	/// <param name="handler">a callable for error handling, forward to let sol2 do the heavy lifting</param>
	/// <param name="tracking">a "bookkeeping" object. you need it or bad things happen is all i really undersood here</param>
	/// <returns>true if the given value at Index looks like a Dim</returns>
	template <typename Handler>
	inline bool sol_lua_check(sol::types<Dim>, lua_State* L, int index,
		Handler&& handler, sol::stack::record& tracking)
	{
		int absidx = lua_absindex(L, index); // normalize the index, since we could get negative ones
		bool ok = sol::stack::check<sol::table>(L, absidx, std::forward<Handler>(handler));
		tracking.use(1);
		return ok;
	}

	/// <summary>
	/// Translate a table into a Dim
	/// </summary>
	/// <param name="L">the lua state</param>
	/// <param name="index">stack index</param>
	/// <param name="tracking">see sol_lua_check, where I am just as confused. but it's important!</param>
	/// <returns>a C++ Dim object, possibly with defaults</returns>
	inline Dim sol_lua_get(sol::types<Dim>, lua_State* L, int index, sol::stack::record& tracking)
	{
		sol::table DimTable = sol::stack::get<sol::table>(L, lua_absindex(L, index), tracking);
		return Dim{
			DimTable.get_or(1, 0.0),
			DimTable.get_or(2, 0.0),
			DimTable.get_or(3, 0),
			DimTable.get_or(4, 0),
		};
	}

	/// <summary>
	/// Converts a Color to a table
	/// </summary>
	/// <param name="L">the lua state</param>
	/// <param name="Color">the C++ Color object</param>
	/// <returns>num values pushed onto the lua stack</returns>
	inline int sol_lua_push(sol::types<Color>, lua_State* L, const Color& Color)
	{
		sol::state_view lua(L);
		sol::table ColorTable = lua.create_table(4, 0);
		ColorTable.add(Color.r);
		ColorTable.add(Color.g);
		ColorTable.add(Color.b);
		ColorTable.add(Color.a);

		return sol::stack::push(L, ColorTable);
	}

	/// <summary>
	/// Returns true if given table looks like a Color.
	/// 
	/// note - never push or pop inside a `check`, checks must be
	/// non-mutating and stack-neutral
	/// </summary>
	/// <typeparam name="Handler"></typeparam>
	/// <param name="L">the lua state</param>
	/// <param name="index">position on the stack</param>
	/// <param name="handler">a callable for error handling, forward to let sol2 do the heavy lifting</param>
	/// <param name="tracking">a "bookkeeping" object. you need it or bad things happen is all i really undersood here</param>
	/// <returns>true if the given value at Index looks like a Color</returns>
	template <typename Handler>
	inline bool sol_lua_check(sol::types<Color>, lua_State* L, int index,
		Handler&& handler, sol::stack::record& tracking)
	{
		int absidx = lua_absindex(L, index); // normalize the index, since we could get negative ones
		bool ok = sol::stack::check<sol::table>(L, absidx, std::forward<Handler>(handler));
		tracking.use(1);
		return ok;
	}

	/// <summary>
	/// Translate a table into a Color
	/// </summary>
	/// <param name="L">the lua state</param>
	/// <param name="index">stack index</param>
	/// <param name="tracking">see sol_lua_check, where I am just as confused. but it's important!</param>
	/// <returns>a C++ Color object, possibly with defaults</returns>
	inline Color sol_lua_get(sol::types<Color>, lua_State* L, int index, sol::stack::record& tracking)
	{
		sol::table ColorTable = sol::stack::get<sol::table>(L, lua_absindex(L, index), tracking);
		return Color{
			(unsigned char)ColorTable.get_or(1, 0),
			(unsigned char)ColorTable.get_or(2, 0),
			(unsigned char)ColorTable.get_or(3, 0),
			(unsigned char)ColorTable.get_or(4, 0),
		};
	}
}

/// <summary>
/// Used to inform sol that it should treat XGUI::Dim as a Lua table
/// instead of userdata
/// </summary>
template <> struct sol::lua_type_of<XGUI::Dim>
: std::integral_constant<sol::type, sol::type::table>
{};

/// <summary>
/// Used to inform sol that it should treat XGUI::Color as a Lua table
/// instead of userdata
/// </summary>
template <> struct sol::lua_type_of<XGUI::Color>
: std::integral_constant<sol::type, sol::type::table>
{};


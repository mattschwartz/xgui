#pragma once

#include "XGUITypes.h"

namespace XGUI
{
	inline bool ContainsBindingExpression(const string& Str)
	{
		// find finds the first occurrence of both
		// so even if there's multiple, this logic should still work
		const size_t OpeningIndex = Str.find('{');
		const size_t ClosingIndex = Str.find('}');

		return OpeningIndex != string::npos
			&& ClosingIndex != string::npos
			&& ClosingIndex > OpeningIndex; // {} yes }{ no
	}

	/// <summary>
	/// Expressions always follow this pattern. ex for 'field':
	/// `{$.field}`
	/// 
	/// An opening and closing brace, with a $ immediately following the opening brace.
	/// a scope is optionally included after $ but we aren't validating that, just that
	/// the intent is to be an expression
	/// </summary>
	/// <param name="Str"></param>
	/// <returns></returns>
	inline bool IsSingleParameterizedString(const string& Str) // I didn't realize how bad at naming i was 
	{
		return UString::ExactlyOneOf(Str, '{') && UString::ExactlyOneOf(Str, '}') &&
			ContainsBindingExpression(Str);
	}

	template <typename T> T Coerce(const string&) = delete;

	template <> inline int Coerce<int>(const string& Str)
	{
		try
		{
			return stoi(Str);
		}
		catch (const out_of_range&)
		{
			SDL_LogError(0, "Failed to coerce to int: '%s'", Str.c_str());
			return 0;
		}
		catch (const invalid_argument&)
		{
			SDL_LogError(0, "Failed to coerce to int: '%s'", Str.c_str());
			return 0;
		}
	}

	template <> inline double Coerce<double>(const string& Str)
	{
		try
		{
			return stod(Str);
		}
		catch (const out_of_range&)
		{
			SDL_LogError(0, "Failed to coerce to double: '%s'", Str.c_str());
			return 0;
		}
		catch (const invalid_argument&)
		{
			SDL_LogError(0, "Failed to coerce to double: '%s'", Str.c_str());
			return 0;
		}
	}

	template <> inline bool Coerce<bool>(const string& Str)
	{
		if (Str == "true")
		{
			return true;
		}
		else if (Str == "false")
		{
			return false;
		}
		else
		{
			SDL_LogError(0, "Failed to coerce bool: '%s'", Str.c_str());
			return false;
		}
	}

	template <> inline ETextAlignment Coerce<ETextAlignment>(const string& Str)
	{
		if (Str == "LEFT")
		{
			return ETextAlignment::Left;
		}
		else if (Str == "CENTER")
		{
			return ETextAlignment::Center;
		}
		else if (Str == "RIGHT")
		{
			return ETextAlignment::Right;
		}
		else
		{
			SDL_LogError(0, "Invalid text align str: '%s'", Str.c_str());
			return ETextAlignment::Left;
		}
	}

	template <> inline string Coerce<string>(const string& Str)
	{
		return Str;
	}

	/// <summary>
	/// Scope = "$app"
	/// Path = [ "theme", "color" ]
	/// </summary>
	struct FBindingLookup
	{
		string Scope;
		vector<string> Path;
		FBindingLookup(const string& Scope, vector<string> Path) : Scope(Scope), Path(Path) {}

		static vector<unique_ptr<FBindingLookup>> FromString(const string& Str)
		{
			vector<unique_ptr<FBindingLookup>> Result;

			bool bOpen = false;
			string BindingExpr;
			for (auto& c : Str)
			{
				if (c == '}')
				{
					bOpen = false;
					auto Lookup = FScopeLookup::FromString(BindingExpr);
					Result.push_back(make_unique<FBindingLookup>(Lookup.ScopeName, Lookup.AccessPath));
					BindingExpr.clear();
				}
				else if (bOpen)
				{
					BindingExpr += c;
				}
				else if (c == '{')
				{
					bOpen = true;
				}
			}

			return Result;
		}
	};

	/// <summary>
	/// used to resolve a binding to a value
	/// </summary>
	/// <typeparam name="T"></typeparam>
	template <typename T>
	struct IBindingResolver
	{
		~IBindingResolver() = default;
		virtual T Resolve(const ViewHandle::ScopeContext& Context) const = 0;
	};

	/// <summary>
	/// Resolves dynamically at runtime based on context
	/// </summary>
	/// <typeparam name="T"></typeparam>
	template <typename T>
	class DynamicBindingResolver : public IBindingResolver<T>
	{
	public:
		DynamicBindingResolver(unique_ptr<FBindingLookup> Lookup) : Lookup(move(Lookup)) {}

		T Resolve(const ViewHandle::ScopeContext& Context) const override
		{
			auto it = Context.find(Lookup->Scope);
			if (it != Context.end() && it->second)
			{
				shared_ptr<FScope> Scope = it->second;
				sol::object Res = Scope->Model;
				size_t i = 0;
				string FullKey = Scope->ScopeName;

				for (; i < Lookup->Path.size() && Res.is<sol::table>(); ++i)
				{
					const string& P = Lookup->Path[i];
					FullKey += "." + P;
					const bool bLeaf = (i == Lookup->Path.size() - 1);

					if (Res.get_type() == sol::type::userdata || Res.get_type() == sol::type::table)
					{
						if (auto It = Scope->UserdataCache.find(FullKey); It != Scope->UserdataCache.end())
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

						if (auto It = Scope->ObjectCache.find(FullKey); It != Scope->ObjectCache.end())
						{
							Res = It->second;
						}
						else
						{
							// otherwise dereference it and cache it
							if (UString::IsInt(P))
							{
								Res = Res.as<sol::table>()[stoi(P)];
							}
							else if (!P.empty())
							{
								Res = Res.as<sol::table>()[P];
							}
							else
							{
								throw XGUI::error("P was empty. FullKey so far: " + FullKey);
							}
							Scope->ObjectCache.emplace(FullKey, Res);
						}

						if (bLeaf)
						{
							if (Res.get_type() == sol::type::userdata)
							{
								Scope->UserdataCache.emplace(FullKey, Res);
							}
						}
						else
						{
							if (Res.valid())
							{
								Scope->UserdataCache.emplace(FullKey, Res);
							}
							else
							{
								Scope->UserdataCache.emplace(FullKey, sol::nullopt);
							}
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
				if (!Res.valid() || i != Lookup->Path.size())
				{
					return T();
				}

				// love this
				// we'll support a limited set of types that we can
				// coerce into a string
				if constexpr (std::is_same_v<T, std::string>)
				{
					switch (Res.get_type())
					{
					case sol::type::number:
						return format("{}", Res.as<double>());

					case sol::type::boolean:
						return format("{}", Res.as<bool>());

					case sol::type::string:
						return Res.as<string>();

					case sol::type::table:
						SDL_LogError(0, "Cannot concat table");
						return string();

					case sol::type::function:
						SDL_LogError(0, "Cannot concat function");
						return string();

					case sol::type::lua_nil:
					case sol::type::none:
						return string(); // technically true


					default:
						SDL_LogError(0, "Unexpected type for string interpolation");
						return string();
					}
				}
				else if (Res.is<T>())
				{
					return Res.as<T>();
				}
				else
				{
					SDL_LogError(0, "Res is not a %s!", typeid(T).name());
					return T();
				}
			}
			SDL_LogError(0, "Scope '%s' doesn't exist", Lookup->Scope.c_str());
			return T();
		}

	private:
		unique_ptr<FBindingLookup> Lookup;
	};

	/// <summary>
	/// Resolves to a static value
	/// </summary>
	/// <typeparam name="T"></typeparam>
	template <typename T>
	class StaticBindingResolver : public IBindingResolver<T>
	{
	public:
		StaticBindingResolver(T Value) : Value(Value) {}

		T Resolve(const ViewHandle::ScopeContext&) const override { return Value; }

	private:
		T Value;
	};

	/// <summary>
	/// Definition of how to compute a value at runtime for
	/// a widget.
	/// Expression = 
	/// </summary>
	struct IRuntimeBinding
	{
		/// <summary>
		/// Allegedly:
		/// because i'm storing IRuntimeBindings on unique_ptrs, this needs to exist
		/// or else UB. 
		/// </summary>
		virtual ~IRuntimeBinding() = default;
		// Order of operations:
		// Bindings -> resolve to each
		// Expression -> find and replace
		// Apply -> take the resulting expression and transform it
		virtual void Apply(const ViewHandle::ScopeContext& Context, FWidget& out) const = 0;
	};

	/// <summary>
	/// great for strings, numbers, bools
	/// </summary>
	/// <typeparam name="T"></typeparam>
	template <typename T>
	class ScalarRuntimeBinding : public IRuntimeBinding
	{
	public:
		static unique_ptr<ScalarRuntimeBinding> FromExpression(const string& Expression, T FWidget::* Member)
		{
			auto Result = unique_ptr<ScalarRuntimeBinding>(new ScalarRuntimeBinding(Member));
			if (IsSingleParameterizedString(Expression))
			{
				Result->StringTemplate = Expression;

				auto Lookups = FBindingLookup::FromString(Expression);

				// todo there can be multiple per string: "HP: {$.hp}/{$.maxHp}"
				if constexpr (std::is_same_v<T, std::string>)
				{
					for (int i = 0; i < Lookups.size(); ++i)
					{
						Result->BindingResolvers.push_back(make_unique<DynamicBindingResolver<string>>(move(Lookups[i])));
					}

					return Result;
				}
				else if (Lookups.size() == 1)
				{
					Result->StringTemplate = Expression;
					Result->BindingResolvers.push_back(make_unique<DynamicBindingResolver<T>>(move(Lookups[0])));
					return Result;
				}
				else
				{
					SDL_LogError(0, "Deparamaterization failed: '%s'", Expression.c_str());
					return nullptr;
				}
			}

			SDL_LogError(0, "Unsupported expression: '%s'", Expression.c_str());
			return nullptr;
		}

		/// <summary>
		/// 
		/// </summary>
		/// <param name="Context">the context as a list of scope available to the widget for resolution</param>
		/// <param name="Widget">object being modified in-place based on the specified Target field</param>
		virtual void Apply(const ViewHandle::ScopeContext& Context, FWidget& Widget) const override
		{
			if constexpr (std::is_same_v<T, std::string>)
			{
				if (StringTemplate.empty()) return;

				string res;
				bool bOpen = false;
				size_t i = 0;
				for (auto& c : StringTemplate)
				{
					if (c == '{')
					{
						bOpen = true;
					}
					else if (!bOpen)
					{
						res += c;
					}
					else if (bOpen && c == '}')
					{
						if (i >= BindingResolvers.size())
						{
							SDL_LogError(0, "Invalid string template: '%s'", StringTemplate.c_str());
							return;
						}
						res += BindingResolvers[i++]->Resolve(Context);
						bOpen = false;
					}
				}
				if (bOpen || i != BindingResolvers.size())
				{
					SDL_LogError(0, "Malformed StringTemplate: '%s'", StringTemplate.c_str());
				}
				Widget.*Member = res;
			}
			else if (BindingResolvers.size() == 1)
			{
				Widget.*Member = BindingResolvers[0]->Resolve(Context);
			}
			else
			{
				SDL_LogError(0, "Wasn't sure how to apply since had multiple resolvers for a non-string");
			}
		}

	private:
		T FWidget::* Member; // member-pointer to FWidget somewhere
		string StringTemplate; // eg "Lv. {$.level}" or "HP: {$.hp}/{$.maxHp}" (includes placeholder)
		vector<unique_ptr<IBindingResolver<T>>> BindingResolvers;

		ScalarRuntimeBinding(T FWidget::* Member) :
			Member(Member),
			StringTemplate(),
			BindingResolvers()
		{
		}
	};

	/// <summary>
	/// A runtime binding for a Dim type.
	/// </summary>
	class DimRuntimeBinding : public IRuntimeBinding
	{
	public:
		/// <summary>
		/// identify and create the bindings based on the provided expression
		/// </summary>
		/// <param name="Expression"></param>
		/// <param name="Member"></param>
		/// <returns></returns>
		static unique_ptr<DimRuntimeBinding> FromExpression(const string& Expression, Dim FWidget::* Member)
		{
			// if it has commas, it must be partially supplied with bindings (static or runtime)
			if (Expression.find(',') != string::npos)
			{
				return FromPartialExpression(Expression, Member);
			}
			else
			{
				return FromFullExpression(Expression, Member);
			}
		}

		void Apply(const ViewHandle::ScopeContext& Context, FWidget& Widget) const override
		{
			if (FullResolver)
			{
				Widget.*Member = FullResolver->Resolve(Context);
			}
			else if (RelX && RelY && AbsX && AbsY)
			{
				Widget.*Member = Dim{
					RelX->Resolve(Context),
					RelY->Resolve(Context),
					AbsX->Resolve(Context),
					AbsY->Resolve(Context)
				};
			}
			else
			{
				SDL_LogError(0, "Failed to apply binding!");
			}
		}

	private:
		Dim FWidget::* Member;

		unique_ptr<IBindingResolver<double>> RelX;
		unique_ptr<IBindingResolver<double>> RelY;
		unique_ptr<IBindingResolver<int>> AbsX;
		unique_ptr<IBindingResolver<int>> AbsY;
		unique_ptr<IBindingResolver<Dim>> FullResolver;

		/// <summary>
		/// the expression will implicitly tell us whether we need to parse a string into a Dim directly
		/// or build the string ourselves out of pieces. Basically it'll come down to how many {}s there
		/// are. We'll need to understand their positiona s well to be able to say
		/// abs1 -> binding1
		/// abs2 -> binding2
		/// </summary>
		/// <param name="Expression"></param>
		/// <param name="Member"></param>
		DimRuntimeBinding(Dim FWidget::* Member) :
			Member(Member),
			RelX(nullptr),
			RelY(nullptr),
			AbsX(nullptr),
			AbsY(nullptr),
			FullResolver(nullptr)
		{
		}

		static unique_ptr<DimRuntimeBinding> FromPartialExpression(const string& Expression, Dim FWidget::* Member)
		{
			using namespace UString;
			auto Parts = Split(Expression);

			if (Parts.size() != 4)
			{
				SDL_LogError(0, "Invalid dimension expression, needs exactly 4 parts: '%s'", Expression.c_str());
				return nullptr;
			}

			// find the bindings
			const string& rel1Str = Parts[0];
			const string& rel2Str = Parts[1];
			const string& abs1Str = Parts[2];
			const string& abs2Str = Parts[3];

			auto Res = unique_ptr<DimRuntimeBinding>(new DimRuntimeBinding(Member));

			// rel1
			if (IsDouble(rel1Str))
			{
				Res->RelX = make_unique<StaticBindingResolver<double>>(stod(rel1Str));
			}
			else if (IsSingleParameterizedString(rel1Str))
			{
				auto Lookups = FBindingLookup::FromString(rel1Str);
				if (Lookups.size() != 1)
				{
					SDL_LogError(0, "Invalid dimension expression: '%s'", Expression.c_str());
					return nullptr;
				}
				Res->RelX = make_unique<DynamicBindingResolver<double>>(move(Lookups[0]));
			}
			else
			{
				SDL_LogError(0, "Invalid dimension expression: '%s'", Expression.c_str());
				return nullptr;
			}

			// rel2
			if (IsDouble(rel2Str))
			{
				Res->RelY = make_unique<StaticBindingResolver<double>>(stod(rel2Str));
			}
			else if (IsSingleParameterizedString(rel2Str))
			{
				auto Lookups = FBindingLookup::FromString(rel2Str);
				if (Lookups.size() != 1)
				{
					SDL_LogError(0, "Invalid dimension expression: '%s'", Expression.c_str());
					return nullptr;
				}
				Res->RelY = make_unique<DynamicBindingResolver<double>>(move(Lookups[0]));
			}
			else
			{
				SDL_LogError(0, "Invalid dimension expression: '%s'", Expression.c_str());
				return nullptr;
			}

			// abs1
			if (IsInt(abs1Str))
			{
				Res->AbsX = make_unique<StaticBindingResolver<int>>(stod(abs1Str));
			}
			else if (IsSingleParameterizedString(abs1Str))
			{
				auto Lookups = FBindingLookup::FromString(abs1Str);
				if (Lookups.size() != 1)
				{
					SDL_LogError(0, "Invalid dimension expression: '%s'", Expression.c_str());
					return nullptr;
				}
				Res->AbsX = make_unique<DynamicBindingResolver<int>>(move(Lookups[0]));
			}
			else
			{
				SDL_LogError(0, "Invalid dimension expression: '%s'", Expression.c_str());
				return nullptr;
			}

			// abs2
			if (IsInt(abs2Str))
			{
				Res->AbsY = make_unique<StaticBindingResolver<int>>(stod(abs2Str));
			}
			else if (IsSingleParameterizedString(abs2Str))
			{
				auto Lookups = FBindingLookup::FromString(abs2Str);
				if (Lookups.size() != 1)
				{
					SDL_LogError(0, "Invalid dimension expression: '%s'", Expression.c_str());
					return nullptr;
				}
				Res->AbsY = make_unique<DynamicBindingResolver<int>>(move(Lookups[0]));
			}
			else
			{
				SDL_LogError(0, "Invalid dimension expression: '%s'", Expression.c_str());
				return nullptr;
			}

			return Res;
		}

		static unique_ptr<DimRuntimeBinding> FromFullExpression(const string& Expression, Dim FWidget::* Member)
		{
			if (!IsSingleParameterizedString(Expression))
			{
				SDL_LogError(0, "Invalid dimension expression: '%s'", Expression.c_str());
				return nullptr;
			}

			auto Result = unique_ptr<DimRuntimeBinding>(new DimRuntimeBinding(Member));
			auto Lookups = FBindingLookup::FromString(Expression);
			if (Lookups.size() != 1)
			{
				SDL_LogError(0, "Invalid dimension expression: '%s'", Expression.c_str());
				return nullptr;
			}
			Result->FullResolver = make_unique<DynamicBindingResolver<Dim>>(move(Lookups[0]));
			return Result;
		}
	};

	class ColorRuntimeBinding : public IRuntimeBinding
	{
	public:
		/// <summary>
		/// identify and create the bindings based on the provided expression
		/// </summary>
		/// <param name="Expression"></param>
		/// <param name="Member"></param>
		/// <returns></returns>
		static unique_ptr<ColorRuntimeBinding> FromExpression(const string& Expression, SDL_Color FWidget::* Member)
		{
			// if it has commas, it must be partially supplied with bindings (static or runtime)
			if (Expression.find(',') != string::npos)
			{
				return FromPartialExpression(Expression, Member);
			}
			else
			{
				return FromFullExpression(Expression, Member);
			}
		}

		void Apply(const ViewHandle::ScopeContext& Context, FWidget& Widget) const override
		{
			if (FullResolver)
			{
				string ColorKey = FullResolver->Resolve(Context);
				XGUI::Color C(ColorKey);
				Widget.*Member = C.ToColor();
			}
			else if (r && g && b && a)
			{
				Widget.*Member = SDL_Color{
					r->Resolve(Context),
					g->Resolve(Context),
					b->Resolve(Context),
					a->Resolve(Context)
				};
			}
			else
			{
				SDL_LogError(0, "Failed to apply binding!");
			}
		}

	private:
		SDL_Color FWidget::* Member;

		unique_ptr<IBindingResolver<unsigned char>> r;
		unique_ptr<IBindingResolver<unsigned char>> g;
		unique_ptr<IBindingResolver<unsigned char>> b;
		unique_ptr<IBindingResolver<unsigned char>> a;
		unique_ptr<IBindingResolver<string>> FullResolver;

		/// <summary>
		/// the expression will implicitly tell us whether we need to parse a string into a Color directly
		/// or build the string ourselves out of pieces. Basically it'll come down to how many {}s there
		/// are. We'll need to understand their position as well to be able to say
		/// abs1 -> binding1
		/// abs2 -> binding2
		/// </summary>
		/// <param name="Expression"></param>
		/// <param name="Member"></param>
		ColorRuntimeBinding(SDL_Color FWidget::* Member) :
			Member(Member),
			r(nullptr),
			g(nullptr),
			b(nullptr),
			a(nullptr),
			FullResolver(nullptr)
		{
		}

		static unique_ptr<ColorRuntimeBinding> FromPartialExpression(const string& Expression, SDL_Color FWidget::* Member)
		{
			using namespace UString;
			auto Parts = Split(Expression);

			if (Parts.size() != 4)
			{
				SDL_LogError(0, "Invalid color expression, needs exactly 4 parts: '%s'", Expression.c_str());
				return nullptr;
			}

			// find the bindings
			const string& rStr = Parts[0];
			const string& gStr = Parts[1];
			const string& bStr = Parts[2];
			const string& aStr = Parts[3];

			auto Res = unique_ptr<ColorRuntimeBinding>(new ColorRuntimeBinding(Member));

			// r
			if (IsInt(rStr))
			{
				Res->r = make_unique<StaticBindingResolver<unsigned char>>(stoi(rStr));
			}
			else if (IsSingleParameterizedString(rStr))
			{
				auto Lookups = FBindingLookup::FromString(rStr);
				if (Lookups.size() != 1)
				{
					SDL_LogError(0, "Invalid color expression: '%s'", Expression.c_str());
					return nullptr;
				}
				Res->r = make_unique<DynamicBindingResolver<unsigned char>>(move(Lookups[0]));
			}
			else
			{
				SDL_LogError(0, "Invalid color expression: '%s'", Expression.c_str());
				return nullptr;
			}

			// g
			if (IsInt(gStr))
			{
				Res->g = make_unique<StaticBindingResolver<unsigned char>>(stoi(gStr));
			}
			else if (IsSingleParameterizedString(gStr))
			{
				auto Lookups = FBindingLookup::FromString(gStr);
				if (Lookups.size() != 1)
				{
					SDL_LogError(0, "Invalid color expression: '%s'", Expression.c_str());
					return nullptr;
				}
				Res->g = make_unique<DynamicBindingResolver<unsigned char>>(move(Lookups[0]));
			}
			else
			{
				SDL_LogError(0, "Invalid color expression: '%s'", Expression.c_str());
				return nullptr;
			}

			// b
			if (IsInt(bStr))
			{
				Res->b = make_unique<StaticBindingResolver<unsigned char>>(stoi(bStr));
			}
			else if (IsSingleParameterizedString(bStr))
			{
				auto Lookups = FBindingLookup::FromString(bStr);
				if (Lookups.size() != 1)
				{
					SDL_LogError(0, "Invalid color expression: '%s'", Expression.c_str());
					return nullptr;
				}
				Res->b = make_unique<DynamicBindingResolver<unsigned char>>(move(Lookups[0]));
			}
			else
			{
				SDL_LogError(0, "Invalid color expression: '%s'", Expression.c_str());
				return nullptr;
			}

			// a
			if (IsInt(aStr))
			{
				Res->a = make_unique<StaticBindingResolver<unsigned char>>(stoi(aStr));
			}
			else if (IsSingleParameterizedString(aStr))
			{
				auto Lookups = FBindingLookup::FromString(aStr);
				if (Lookups.size() != 1)
				{
					SDL_LogError(0, "Invalid color expression: '%s'", Expression.c_str());
					return nullptr;
				}
				Res->a = make_unique<DynamicBindingResolver<unsigned char>>(move(Lookups[0]));
			}
			else
			{
				SDL_LogError(0, "Invalid color expression: '%s'", Expression.c_str());
				return nullptr;
			}

			return Res;
		}

		static unique_ptr<ColorRuntimeBinding> FromFullExpression(const string& Expression, SDL_Color FWidget::* Member)
		{
			if (!IsSingleParameterizedString(Expression))
			{
				SDL_LogError(0, "Invalid color expression: '%s'", Expression.c_str());
				return nullptr;
			}

			auto Result = unique_ptr<ColorRuntimeBinding>(new ColorRuntimeBinding(Member));
			auto Lookups = FBindingLookup::FromString(Expression);
			if (Lookups.size() != 1)
			{
				SDL_LogError(0, "Invalid color expression: '%s'", Expression.c_str());
				return nullptr;
			}
			Result->FullResolver = make_unique<DynamicBindingResolver<string>>(move(Lookups[0]));
			return Result;
		}
	};
}


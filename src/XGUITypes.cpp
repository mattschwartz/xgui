#include "XGUITypes.h"
#include "MessageBroker.h"
#include "AssetLoader.h"
#include "LuaLoader.h"

XGUI::ViewHandle::ViewHandle(const string& ScopeName, sol::table ScopeData) : 
	bDirty(false),
	bFilthy(false),
	DataResolver(),
	Self(make_shared<FScope>(ScopeName, move(ScopeData))),
	Scopes(),
	Controller(),
	Subscriptions()
{
	// no anonymous scope
}

XGUI::ViewHandle::ViewHandle(const string& ScopeName, const ScopeContext& Inherited) :
	bDirty(false),
	bFilthy(false),
	DataResolver(),
	Self(make_shared<FScope>(ScopeName, sol::lua_nil)),
	Scopes(Inherited),
	Controller(),
	Subscriptions()
{
	// overrides whatever might be in Scope for this View
	// and doesn't change the inherited scope
	Scopes[AnonymousScope] = Scopes[ScopeName] = Self;
}

void XGUI::ViewHandle::RegisterEvent(const string& Topic, sol::protected_function Callback)
{
	auto& Broker = MessageBroker::Only();
	auto Sub = make_shared<Subscription>(Topic, Callback);
	Broker.Subscribe(Sub);
	Subscriptions.push_back(Sub);
}

void XGUI::ViewHandle::Broadcast(const string& Topic, sol::object Message)
{
	MessageBroker::Only().ScriptBroadcast(Topic, Message);
}

void XGUI::ViewHandle::Refresh()
{

	for (auto& [key, value] : Scopes)
	{
		if (bFilthy) value->UserdataCache.clear();
		value->ObjectCache.clear();
	}

	if (bFilthy)
	{
		auto ParentView = DataResolver.first;
		auto& Index = DataResolver.second;
		if (ParentView && !Index.empty())
		{
			auto Data = ParentView->FindInModel<sol::table>(Index);
			if (Controller && Controller->Controller.valid())
			{
				sol::protected_function OnDataChanged = Controller->Controller["onDataChanged"];
				if (OnDataChanged.valid())
				{
					OnDataChanged(Data);
				}
			}
			else
			{
				SetModel(Data);
			}
		}
	}
}

XGUI::Color::Color(const string& ColorStr) : r(0), g(0), b(0), a(0)
{
	auto Parts = UString::Split(ColorStr);
	if (Parts.size() == 4)
	{
		if (UString::IsInt(Parts[0])) r = stoi(Parts[0]);
		if (UString::IsInt(Parts[1])) g = stoi(Parts[1]);
		if (UString::IsInt(Parts[2])) b = stoi(Parts[2]);
		if (UString::IsInt(Parts[3])) a = stoi(Parts[3]);
	}
}

XGUI::Dim::Dim(const string& DimStr) : rel1(), rel2(), abs1(), abs2()
{
	auto Parts = UString::Split(DimStr);
	if (Parts.size() == 4)
	{
		if (UString::IsDouble(Parts[0])) rel1 = stod(Parts[0]);
		if (UString::IsDouble(Parts[1])) rel2 = stod(Parts[1]);
		if (UString::IsInt(Parts[2])) abs1 = stoi(Parts[2]);
		if (UString::IsInt(Parts[3])) abs2 = stoi(Parts[3]);
	}
}

void XGUI::FController::Refresh(ViewHandle* View, sol::optional<sol::table> Data)
{
	sol::protected_function_result FnResult = Factory(View, Data);
	if (!FnResult.valid())
	{
		sol::error e = FnResult;
		throw XGUI::error(format("Factory failed to construct: {}", e.what()));
	}

	if (FnResult.get_type() != sol::type::table)
	{
		throw XGUI::error("Controller is not a table");
	}

	Controller = FnResult;
}

unique_ptr<XGUI::FController> XGUI::FController::Load(const string& ControllerFilepath, ViewHandle* View, sol::table Data)
{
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
	sol::protected_function_result FnResult = Factory(View, Data);
	if (!FnResult.valid())
	{
		sol::error e = FnResult;
		throw XGUI::error(format("Factory failed to construct: {}", e.what()));
	}

	if (FnResult.get_type() != sol::type::table)
	{
		throw XGUI::error("Controller is not a table");
	}

	// todo - this all needs to move into a reseat or something method
	sol::table TblResult = FnResult;

	return make_unique<FController>(ControllerFilepath, Factory, TblResult);
}

#include "XGUITypes.h"
#include "MessageBroker.h"

XGUI::ViewHandle::ViewHandle(const string& ScopeName, sol::table ScopeData) : 
	Self(make_shared<FScope>(ScopeName, move(ScopeData))),
	Scopes(),
	Controller(),
	State(),
	Subscriptions()
{
	// no anonymous scope
}

XGUI::ViewHandle::ViewHandle(const string& ScopeName, const ScopeContext& Inherited) :
	Self(make_shared<FScope>(ScopeName, sol::lua_nil)),
	Scopes(Inherited),
	Controller(),
	State(),
	Subscriptions()
{
	// overrides whatever might be in Scope for this View
	// and doesn't change the inherited scope
	Scopes[AnonymousScope] = Scopes[ScopeName] = Self;
}

void XGUI::ViewHandle::RegisterEvent(string Topic, sol::protected_function Callback)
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

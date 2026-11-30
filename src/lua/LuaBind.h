/**
 * @file LuaBind.h
 * @brief C++ 对象到 Lua 的绑定初始化，注册 metatable 和全局函数。
 */

//---------------------------------------------------------

#pragma once

struct lua_State;
class CMainObject;

// 初始化绑定（注册 metatable 和全局函数）
void lua_bind_init(lua_State* L);

// 压入一个带异常护栏的 C 函数：C++ 异常就地转成 Lua error，不穿越 Lua 栈帧。
// 供绕开注册表的散装注册点（require 的文件加载器等）复用同一道护栏。
void lua_bind_push_guarded(lua_State* L, int (*fn)(lua_State*));

// 把一个 C++ 对象压入 Lua 栈（作为 userdata）
void lua_bind_push_object(lua_State* L, CMainObject* obj);

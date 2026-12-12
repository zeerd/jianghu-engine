// test_skill_usages.cpp - 技能 usages 清单与 enable 判定契约
//
// 构建与运行：.\run-unit-tests.ps1（仓库根目录）
//
// 脚本以 usages = { "force", "unarmed" } 静态声明可 enable 的技能种类，
// 种类即同名基础技能名。引擎只做两件事：create 期读清单、enable 期判成员。
// 清单外的种类一律拒绝，C++ 侧不维护任何候选全集。
//
#include "pch.h"

#include <string>

#include "LuaSkill.h"
#include "Skill.h"
#include "test_lua_env.h"

class SkillUsagesTest : public ::testing::Test {
protected:
    void SetUp() override { ASSERT_NE(ensure_lua_env(), nullptr); }
};

// 声明的种类逐项可 enable，清单外的种类被拒
TEST_F(SkillUsagesTest, CanEnable_AcceptsDeclaredKindsOnly)
{
    CLuaSkill skill("enable_sample");
    skill.create();

    EXPECT_TRUE(skill.can_enable("force"));
    EXPECT_TRUE(skill.can_enable("unarmed"));
    EXPECT_FALSE(skill.can_enable("sword")) << "清单外的种类必须被拒";
    EXPECT_FALSE(skill.can_enable("nope")) << "未知种类必须被拒";
}

// base_skill 串按声明序拼接（逐项带尾逗号，E= 字节与镜像 NPC 的读法都依赖它）
TEST_F(SkillUsagesTest, BaseSkillString_FollowsDeclarationOrder)
{
    CLuaSkill skill("enable_sample");
    skill.create();

    EXPECT_STREQ(skill.querystr("base_skill"), "force,unarmed,");
}

// 未声明 usages 的技能（基础技能本身）不占任何槽
TEST_F(SkillUsagesTest, SkillWithoutUsages_EnablesNothing)
{
    CLuaSkill skill("sword");
    skill.create();

    EXPECT_FALSE(skill.can_enable("sword"))
        << "基础技能不需要也不接受被 enable";
    EXPECT_STREQ(skill.querystr("base_skill"), "");
}

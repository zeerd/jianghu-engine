#ifndef GAME_CONFIG_H
#define GAME_CONFIG_H

/**
 * @file GameConfig.h
 * @brief 服务器配置：config.ini 的 [server] / [party] / [bank] 三段设置。
 */

#include "IniParser.h"
#include "MainConfig.h"

/**
 * @brief 服务器配置。启动时由 init() 从 config.ini 读入，运行期只读；
 *        各访问器按所属 section 分组，键的语义与默认值见 config.ini
 * 对应段注释。
 */
class CGameConfig {
public:
    // 启动时读入 config.ini（服务器启动时调用一次）
    static void init();

    // --- [server] 玩法开关 ---

    // 内功等级计入最大气血加成
    static bool force_add_hp() { return s_force_add_hp; }

    // 内功互冲突检查关闭（1=不检查内功冲突）
    static bool no_force_conflict() { return s_no_force_conflict; }

    // 施法不要求已准备内功（1=拥有任意内功即可施法）
    static bool force_no_need_prepare() { return s_force_no_need_prepare; }

    // 背叛师门者一律不得学艺（1=不再按技能差放行）
    static bool no_betrayer_valid() { return s_no_betrayer_valid; }

    // 指令限流（1=16 条/5 秒边界丢弃；0=关闭）
    static bool rate_limit() { return s_rate_limit; }

    // --- [party] 组队 ---

    // 队伍最大人数（包括队长），范围 2-10
    static int max_members() { return s_max_members; }

    // 是否启用组队经验共享：
    // true  = 按原逻辑分享经验
    // false = 只要组队了，所有人（包括队长）都不得经验
    static bool share_exp() { return s_share_exp; }

    // 队员跟随队长自动进入战斗
    static bool auto_follow_fight() { return s_auto_follow_fight; }

    // 夫妻组队允许的等级差，范围 0-50
    static int couple_level_diff() { return s_couple_level_diff; }

    // --- [bank] 钱庄 ---

    // 存款日志升 INFO 的金额门槛：存入金额达到该值才记 INFO，低于该值只记
    // DEBUG——常规存取流水不占 INFO 级，排查时把 [log] level 调到 debug
    // 即可看到全部流水；0 = 全部存款都记 INFO
    static money_t deposit_log_info_min() { return s_deposit_log_info_min; }

private:
    static bool s_force_add_hp;
    static bool s_no_force_conflict;
    static bool s_force_no_need_prepare;
    static bool s_no_betrayer_valid;
    static bool s_rate_limit;
    static int s_max_members;
    static bool s_share_exp;
    static bool s_auto_follow_fight;
    static int s_couple_level_diff;
    static money_t s_deposit_log_info_min;
};

#endif  // GAME_CONFIG_H

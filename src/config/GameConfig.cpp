/**
 * @file GameConfig.cpp
 * @brief 服务器配置的静态成员与初始化实现 */

#include "GameConfig.h"

namespace {
// 未配置 [bank] deposit_log_info_min 时的门槛默认值
constexpr money_t DEFAULT_DEPOSIT_LOG_INFO_MIN = 1000000;
}  // namespace

bool CGameConfig::s_force_add_hp            = false;
bool CGameConfig::s_no_force_conflict       = false;
bool CGameConfig::s_force_no_need_prepare   = false;
bool CGameConfig::s_no_betrayer_valid       = false;
bool CGameConfig::s_rate_limit              = true;
int CGameConfig::s_max_members              = 4;
bool CGameConfig::s_share_exp               = true;
bool CGameConfig::s_auto_follow_fight       = true;
int CGameConfig::s_couple_level_diff        = 10;
money_t CGameConfig::s_deposit_log_info_min = DEFAULT_DEPOSIT_LOG_INFO_MIN;

void CGameConfig::init()
{
    // [server] 玩法开关
    s_force_add_hp      = ini_get_bool("server", "force_add_hp", 0) != 0;
    s_no_force_conflict = ini_get_bool("server", "no_force_conflict", 0) != 0;
    s_force_no_need_prepare
        = ini_get_bool("server", "force_no_need_prepare", 0) != 0;
    s_no_betrayer_valid = ini_get_bool("server", "no_betrayer_valid", 0) != 0;
    s_rate_limit        = ini_get_bool("server", "rate_limit", 1) != 0;

    // [party] 组队
    s_max_members = ini_get_int("party", "max_members", 4);
    if (s_max_members < 2) s_max_members = 2;
    if (s_max_members > 10) s_max_members = 10;

    s_share_exp = ini_get_bool("party", "share_exp", 1);

    s_auto_follow_fight = ini_get_bool("party", "auto_follow_fight", 1);

    s_couple_level_diff = ini_get_int("party", "couple_level_diff", 10);
    if (s_couple_level_diff < 0) s_couple_level_diff = 0;
    if (s_couple_level_diff > 50) s_couple_level_diff = 50;

    // [bank] 钱庄
    s_deposit_log_info_min = ini_get_int64("bank", "deposit_log_info_min",
                                           DEFAULT_DEPOSIT_LOG_INFO_MIN);
    if (s_deposit_log_info_min < 0) s_deposit_log_info_min = 0;
}

#include "CmdUser.h"
#include "../skill/Skill.h"
#include "../interfaces/IClientObject.h"

// skill
// 查看who的技能。
int CCmdUser::skill(CChar* me, int32_t target, char* arg)
{
    CChar* target_char = get_room_char(me, target);
    if (!target_char) target_char = me;

    // 判断me是否有权限看who的技能。
    if (!is_wizard(me) && me != target_char && !is_relative(me, target_char)
        && !target_char->recognize_apprentice(me))
        return notify_fail("你无权查看对方技能。");

    target_char->flush_my_skill(me);
    return 1;
}

// 下载技能
int CCmdUser::download_skill(CChar* me, int32_t target, char* arg)
{
    CSkill* sk;

    if (!(sk = load_skill(arg))) return 0;
    if (sk->query("selfcreate")) sk->reset(me);
    sk->download(me);
    return 1;
}

// 下载物件
int CCmdUser::download_object(CChar* me, int32_t target, char* arg)
{
    CContainer* obj;

    if ((obj = find_object(target)))
        dynamic_cast<IClientObject*>(obj)->download(me);
    return 1;
}

int CCmdUser::downloaduser(CChar* me, int32_t target, char* arg)
{
    CUser* target_char = find_player(target);
    if (!target_char) return 0;

    static_cast<CUser*>(me)->receive_user_info(target_char);
    return 1;
}

// test_db_layer.cpp — 真实 db 业务逻辑的单元测试
//
// 架构：
//   - SqlContainer.cpp / SqlAccount.cpp / SqlCharge.cpp 编译进测试二进制
//   - g_db 指向 MockDatabase（实现 IDatabase 接口）
//   - 测试通过 SQL 字符串验证业务逻辑正确性
//
// 这样 coverage 工具会统计真实业务代码的执行覆盖。

#include "pch.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <map>
#include "Container.h"
#include "Crypto.h"
#include "IDatabase.h"
#include "IniParser.h"
#include "Sql.h"
#include "mock/mock_database.h"
#include "test_credential_sql.h"
#include "test_log_hits.h"

// 全局 mock 实例（测试 fixture 设置/恢复 g_db）
static MockDatabase* s_mockDb = nullptr;

extern IDatabase* g_db;

// ====================================================================
// 测试夹具：每次测试前重置 g_db
// ====================================================================
class DbLayerTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        s_mockDb = new MockDatabase();
        g_db     = s_mockDb;
    }
    void TearDown() override
    {
        g_db = nullptr;
        delete s_mockDb;
        s_mockDb = nullptr;
    }

    // 预置「主密码已以哈希存储」的账号行（查询三列：明文、盐、哈希）
    void PresetHashedLoginCredential(const std::string& pass)
    {
        std::string salt, hash;
        ASSERT_TRUE(make_password_credential(pass.c_str(), salt, hash));
        s_mockDb->SetQueryResultMatching(
            "select cc_passwd, cc_passwd_salt, cc_passwd_hash",
            MockDatabase::MakeSingleRow({"", salt, hash}));
    }

    // 预置「主密码仍是历史明文」的账号行（哈希列为空）
    void PresetLegacyLoginCredential(const std::string& plaintext)
    {
        s_mockDb->SetQueryResultMatching(
            "select cc_passwd, cc_passwd_salt, cc_passwd_hash",
            MockDatabase::MakeSingleRow({plaintext, "", ""}));
    }

    // 预置「暗码已以哈希存储」的账号行（查询两列：盐、哈希）
    void PresetHashedVerifyCredential(const std::string& pass)
    {
        std::string salt, hash;
        ASSERT_TRUE(make_password_credential(pass.c_str(), salt, hash));
        s_mockDb->SetQueryResultMatching(
            "select cc_verifypass_salt, cc_verifypass_hash",
            MockDatabase::MakeSingleRow({salt, hash}));
    }

    // 预置「暗码仍是历史形态」的账号行（哈希列为空）
    void PresetLegacyVerifyCredential()
    {
        s_mockDb->SetQueryResultMatching(
            "select cc_verifypass_salt, cc_verifypass_hash",
            MockDatabase::MakeSingleRow({"", ""}));
    }
};

// ====================================================================
// SqlContainer.cpp — 容器 CRUD
// ====================================================================

TEST_F(DbLayerTest, SaveContainer_Insert)
{
    // execute 返回 0 = 成功
    EXPECT_TRUE(
        db_save_container("t_item", "sword_01", "铁剑", "data1", false));
    // 验证生成了正确的 INSERT SQL
    std::string sql = s_mockDb->GetLastSql();
    EXPECT_NE(sql.find("insert"), std::string::npos);
    EXPECT_NE(sql.find("t_item"), std::string::npos);
    EXPECT_NE(sql.find("sword_01"), std::string::npos);
}

TEST_F(DbLayerTest, SaveContainer_Update)
{
    EXPECT_TRUE(db_save_container("t_item", "sword_01", "铁剑", "data2", true));
    std::string sql = s_mockDb->GetLastSql();
    EXPECT_NE(sql.find("update"), std::string::npos);
    EXPECT_NE(sql.find("data2"), std::string::npos);
}

TEST_F(DbLayerTest, SaveContainer_ExecuteFails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_FALSE(
        db_save_container("t_item", "sword_01", "铁剑", "data", false));
}

TEST_F(DbLayerTest, LoadContainer_Found)
{
    DbResultSet rs = MockDatabase::MakeSingleRow({"the_data"});
    s_mockDb->SetQueryResult(
        "select obj_data from t_item where obj_id='sword_01'", rs);

    std::string data;
    EXPECT_EQ(DbLoadResult::Loaded,
              db_load_container("t_item", "sword_01", data));
    EXPECT_EQ(data, "the_data");
}

TEST_F(DbLayerTest, LoadContainer_NotFound)
{
    // 默认空结果
    std::string data;
    EXPECT_EQ(DbLoadResult::NotFound,
              db_load_container("t_item", "nonexistent", data));
}

TEST_F(DbLayerTest, LoadContainer_QueryFails)
{
    s_mockDb->SetShouldFail(true);
    std::string data;
    EXPECT_EQ(DbLoadResult::Error, db_load_container("t_item", "x", data));
}

TEST_F(DbLayerTest, DeleteContainer)
{
    EXPECT_TRUE(db_delete_container("t_npc", "npc_01"));
    std::string sql = s_mockDb->GetLastSql();
    EXPECT_NE(sql.find("delete"), std::string::npos);
    EXPECT_NE(sql.find("t_npc"), std::string::npos);
}

TEST_F(DbLayerTest, DeleteContainer_Fails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_FALSE(db_delete_container("t_npc", "npc_01"));
}

TEST_F(DbLayerTest, LockContainer_QueryCurrentState)
{
    DbResultSet rs = MockDatabase::MakeSingleRow({"0"});
    s_mockDb->SetQueryResult(
        "select obj_lock from t_item where obj_id='chest_01'", rs);

    int current_lock = -1;
    EXPECT_TRUE(db_lock_container("t_item", "chest_01", 1, current_lock));
    EXPECT_EQ(current_lock, 0);
}

TEST_F(DbLayerTest, LockContainer_AlreadyLocked)
{
    DbResultSet rs = MockDatabase::MakeSingleRow({"1"});
    s_mockDb->SetQueryResult(
        "select obj_lock from t_item where obj_id='chest_01'", rs);

    int current_lock = -1;
    // 锁状态=1，请求锁=1 → 冲突
    EXPECT_FALSE(db_lock_container("t_item", "chest_01", 1, current_lock));
    EXPECT_EQ(current_lock, 1);
}

TEST_F(DbLayerTest, LockContainer_QueryFails)
{
    s_mockDb->SetShouldFail(true);
    int cl = -1;
    EXPECT_FALSE(db_lock_container("t_item", "x", 1, cl));
}

// ====================================================================
// SqlContainer.cpp — 箱子 (使用通用容器接口操作 t_box)
// ====================================================================

TEST_F(DbLayerTest, LoadRoomBoxes_Found)
{
    DbRow r0;
    r0.columns.push_back("box_data_0");
    DbResultSet rs0;
    rs0.rows.push_back(r0);
    DbRow r1;
    r1.columns.push_back("box_data_1");
    DbResultSet rs1;
    rs1.rows.push_back(r1);

    // 通用容器接口按 obj_id 精确取数，预置两条各自的查询结果
    s_mockDb->SetQueryResult(
        "select obj_data from t_box where obj_id='road1_0'", rs0);
    s_mockDb->SetQueryResult(
        "select obj_data from t_box where obj_id='road1_1'", rs1);

    std::vector<std::string> boxes;
    std::string data;
    EXPECT_EQ(DbLoadResult::Loaded,
              db_load_container("t_box", "road1_0", data));
    boxes.push_back(data);
    EXPECT_EQ(DbLoadResult::Loaded,
              db_load_container("t_box", "road1_1", data));
    boxes.push_back(data);
    EXPECT_EQ((int)boxes.size(), 2);
    EXPECT_EQ(boxes[0], "box_data_0");
    EXPECT_EQ(boxes[1], "box_data_1");
}

TEST_F(DbLayerTest, LoadRoomBoxes_Empty)
{
    std::vector<std::string> boxes;
    std::string data;
    EXPECT_EQ(DbLoadResult::NotFound,
              db_load_container("t_box", "empty_room_0", data));
    EXPECT_EQ((int)boxes.size(), 0);
}

// ====================================================================
// SqlAccount.cpp — 用户账号
// ====================================================================

TEST_F(DbLayerTest, set_online_flag)
{
    EXPECT_TRUE(db_set_online_flag("1", 3));
    std::string sql = s_mockDb->GetLastSql();
    EXPECT_NE(sql.find("cc_server"), std::string::npos);
    EXPECT_NE(sql.find("1"), std::string::npos);
}

TEST_F(DbLayerTest, SetOnlineFlag_Fails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_FALSE(db_set_online_flag("1", 3));
}

TEST_F(DbLayerTest, QueryServer_Found)
{
    DbResultSet rs = MockDatabase::MakeSingleRow({"5"});
    s_mockDb->SetQueryResult("select cc_server from jianghudb where cc_id = 1",
                             rs);
    EXPECT_EQ(db_query_server("1"), 5);
}

TEST_F(DbLayerTest, QueryServer_NotFound)
{
    EXPECT_EQ(db_query_server("9999"), -1);
}

TEST_F(DbLayerTest, QueryServer_Fails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_EQ(db_query_server("1"), -1);
}

TEST_F(DbLayerTest, SetFreeze)
{
    EXPECT_TRUE(db_set_freeze("1", 1));
    std::string sql = s_mockDb->GetLastSql();
    EXPECT_NE(sql.find("cc_freeze"), std::string::npos);
}

TEST_F(DbLayerTest, QueryFreeze_Found)
{
    DbResultSet rs = MockDatabase::MakeSingleRow({"1"});
    s_mockDb->SetQueryResult("select cc_freeze from jianghudb where cc_id=1",
                             rs);
    EXPECT_EQ(db_query_freeze("1"), 1);
}

TEST_F(DbLayerTest, QueryFreeze_NotFound_Default1)
{
    // 不存在时默认返回 1（冻结）
    EXPECT_EQ(db_query_freeze("9999"), 1);
}

TEST_F(DbLayerTest, change_password)
{
    EXPECT_TRUE(db_change_password("1", "newpass"));
    std::string sql = s_mockDb->GetLastSql();
    EXPECT_NE(sql.find("update jianghudb set cc_passwd=''"), std::string::npos)
        << "明文列写入即清空";
    EXPECT_TRUE(credential_sql::matches(sql, "cc_passwd", "newpass"))
        << "落库哈希对应新口令";
    EXPECT_EQ(sql.find("newpass"), std::string::npos) << "口令明文不得进 SQL";
}

// 写路径契约：密码先剥单引号（与登录/注册同语义），再按规范化后的形态派生
TEST_F(DbLayerTest, ChangePassword_QuoteStrippedBeforeHash)
{
    EXPECT_TRUE(db_change_password("1", "a'b'c"));
    std::string sql = s_mockDb->GetLastSql();
    EXPECT_EQ(sql.find("a'b"), std::string::npos) << "裸引号不得进 SQL";
    EXPECT_TRUE(credential_sql::matches(sql, "cc_passwd", "abc"))
        << "剥引号后的形态才参与派生（与登录比对形态一致）";
}

TEST_F(DbLayerTest, ChangePassword_Fails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_FALSE(db_change_password("1", "newpass"));
}

// 空口令不得落库：改密入口收到空口令直接失败，且不产生任何写操作
TEST_F(DbLayerTest, ChangePassword_EmptyPasswordRejected)
{
    EXPECT_FALSE(db_change_password("1", ""));
    EXPECT_FALSE(s_mockDb->ExecutedContaining("update"))
        << "空口令不得派生成凭据写进库";
}

// 暗码同契约：空口令不得落库
TEST_F(DbLayerTest, ChangeVerifyPassword_EmptyPasswordRejected)
{
    EXPECT_FALSE(db_change_verify_password("1", ""));
    EXPECT_FALSE(s_mockDb->ExecutedContaining("update"))
        << "空口令不得派生成凭据写进库";
}

TEST_F(DbLayerTest, change_verify_password)
{
    EXPECT_TRUE(db_change_verify_password("1", "newpass"));
    std::string sql = s_mockDb->GetLastSql();
    EXPECT_NE(sql.find("update jianghudb set cc_verifypass=''"),
              std::string::npos)
        << "旧明文/弱哈希列写入即清空";
    EXPECT_TRUE(credential_sql::matches(sql, "cc_verifypass", "newpass"))
        << "落库哈希对应新暗码";
}

// 暗码写路径：单引号替换为空格（与 LoginAuth 调用口径一致）后参与派生
TEST_F(DbLayerTest, ChangeVerifyPassword_QuoteReplacedBeforeHash)
{
    EXPECT_TRUE(db_change_verify_password("1", "x'y"));
    std::string sql = s_mockDb->GetLastSql();
    EXPECT_EQ(sql.find("x'y"), std::string::npos) << "裸引号不得进 SQL";
    EXPECT_TRUE(credential_sql::matches(sql, "cc_verifypass", "x y"))
        << "暗码契约：单引号替换为空格后参与派生";
}

// ====================================================================
// SqlAccount.cpp — 频道/社交
// ====================================================================

TEST_F(DbLayerTest, QueryRecruit)
{
    DbResultSet rs;
    DbRow row;
    row.columns.push_back("2");     // re_id
    row.columns.push_back("张三");  // re_name
    row.columns.push_back("100");   // re_exp
    row.columns.push_back("1");     // re_apprentice
    rs.rows.push_back(row);
    s_mockDb->SetQueryResult(
        "select re_id, re_name, re_exp, re_apprentice from "
        "recruit_exp where re_master=1",
        rs);

    DbResultSet result;
    EXPECT_TRUE(db_query_recruit("1", result));
    EXPECT_EQ(result.size(), 1);
}

TEST_F(DbLayerTest, UpdateRecruit_Insert)
{
    // 查询返回空（触发 INSERT）
    EXPECT_TRUE(db_update_recruit("1", "2", "学徒", 100, 1));
    std::string sql = s_mockDb->GetLastSql();
    EXPECT_NE(sql.find("insert"), std::string::npos);
    EXPECT_NE(sql.find("recruit_exp"), std::string::npos);
}

TEST_F(DbLayerTest, UpdateRecruit_Update)
{
    // 查询返回已有记录（触发 UPDATE）
    DbResultSet rs = MockDatabase::MakeSingleRow({"50"});
    s_mockDb->SetQueryResult(
        "select re_exp from recruit_exp where re_master=1 and re_id=2", rs);

    EXPECT_TRUE(db_update_recruit("1", "2", "新名", 200, 1));
    std::string sql = s_mockDb->GetLastSql();
    EXPECT_NE(sql.find("update"), std::string::npos);
}

TEST_F(DbLayerTest, UpdateRelative_Insert_NoFlag)
{
    EXPECT_TRUE(db_update_relative("1", "2", 500, -1));
    std::string sql = s_mockDb->GetLastSql();
    EXPECT_NE(sql.find("insert"), std::string::npos);
    // flag=-1 时 cc_relative 应为 0
    EXPECT_NE(sql.find("0)"), std::string::npos);
}

TEST_F(DbLayerTest, UpdateRelative_Update_WithFlag)
{
    DbResultSet rs = MockDatabase::MakeSingleRow({"100"});
    s_mockDb->SetQueryResult(
        "select cc_point from relative where cc_id=1 and cc_other=2", rs);

    EXPECT_TRUE(db_update_relative("1", "2", 500, 1));
    std::string sql = s_mockDb->GetLastSql();
    EXPECT_NE(sql.find("update"), std::string::npos);
}

TEST_F(DbLayerTest, QueryRelative_Found)
{
    DbResultSet rs;
    DbRow row;
    row.columns.push_back("500");  // cc_point
    row.columns.push_back("1");    // cc_relative
    rs.rows.push_back(row);
    s_mockDb->SetQueryResult(
        "select cc_point, cc_relative from relative where cc_id=1 "
        "and cc_other=2",
        rs);

    long point = -1;
    int rel    = -1;
    EXPECT_TRUE(db_query_relative("1", "2", point, rel));
    EXPECT_EQ(point, 500);
    EXPECT_EQ(rel, 1);
}

TEST_F(DbLayerTest, QueryRelative_NotFound)
{
    long point = -1;
    int rel    = -1;
    EXPECT_FALSE(db_query_relative("999", "888", point, rel));
}

// ====================================================================
// SqlConfig.cpp：库类型是配置值，开机脚本据此选建表方言
// ====================================================================

// 未配置 type → 回退 mysql（与 init_sql_server 的默认值一致）
TEST(DbCoreLink, GetDbType_DefaultsToMysql)
{
    ini_load("tests/unit/test_config.ini");  // 该配置未声明 type

    EXPECT_STREQ(get_db_type(), "mysql");
}

// 配置给出 sqlite → 返回 sqlite：data/card_core.init_table 的方言分支
// （开机登记 DDL 时还没连库）全靠它选对建表语句
TEST(DbCoreLink, GetDbType_ReadsConfiguredType)
{
    ini_load("tests/unit/test_db_type.ini");
    EXPECT_STREQ(get_db_type(), "sqlite");

    ini_load("tests/unit/test_config.ini");  // 恢复全局配置，不污染后续用例
}

// ====================================================================
// 补充测试：覆盖错误路径、空结果、边界条件
// ====================================================================

// --- SqlAccount.cpp: db_verify_password ---

// 历史形态（哈希列为空）：SQL 侧等值比对命中 → 通过并就地迁移为哈希
TEST_F(DbLayerTest, VerifyPassword_Found)
{
    PresetLegacyVerifyCredential();
    DbResultSet rs = MockDatabase::MakeSingleRow({"测试用户"});
    s_mockDb->SetQueryResultMatching("cc_verifypass=OLD_PASSWORD('pass')", rs);

    EXPECT_TRUE(db_verify_password("1", "pass"));

    std::string sql = s_mockDb->GetLastSql();
    EXPECT_NE(sql.find("update jianghudb set cc_verifypass=''"),
              std::string::npos)
        << "历史行校验通过后原地迁移，旧列清空";
    EXPECT_TRUE(credential_sql::matches(sql, "cc_verifypass", "pass"));
}

// 哈希形态：重算派生比对，命中即通过（不再走 SQL 等值分支）
TEST_F(DbLayerTest, VerifyPassword_HashedMatch)
{
    PresetHashedVerifyCredential("secret1");
    EXPECT_TRUE(db_verify_password("1", "secret1"));
    EXPECT_FALSE(s_mockDb->ExecutedContaining("OLD_PASSWORD"))
        << "哈希行不得再走历史比对";
    EXPECT_FALSE(s_mockDb->ExecutedContaining("update")) << "哈希行无需迁移";
}

TEST_F(DbLayerTest, VerifyPassword_HashedMismatch)
{
    PresetHashedVerifyCredential("secret1");
    EXPECT_FALSE(db_verify_password("1", "wrong"));
}

// 账号存在但暗码不匹配：历史比对无命中 → false
TEST_F(DbLayerTest, VerifyPassword_EmptyResult)
{
    PresetLegacyVerifyCredential();
    EXPECT_FALSE(db_verify_password("1", "wrong"));
}

// 暗码未设置（历史两列皆空）时空校验放行——新号首次设暗码前的口令确认
// 靠这条语义；但「未设置」本就没有凭据，空口令不得被派生成哈希落库
TEST_F(DbLayerTest, VerifyPassword_EmptyOnUnsetPassesWithoutWritingCredential)
{
    PresetLegacyVerifyCredential();
    DbResultSet rs = MockDatabase::MakeSingleRow({"u"});
    // mock 走 MySQL 方言：历史比对串是 OLD_PASSWORD('')
    s_mockDb->SetQueryResultMatching("cc_verifypass=OLD_PASSWORD('')", rs);

    EXPECT_TRUE(db_verify_password("1", "")) << "未设置暗码时的空校验必须放行";
    EXPECT_FALSE(s_mockDb->ExecutedContaining("update"))
        << "空口令不得派生成凭据落库";
}

// 账号不存在（首查无行）→ false
TEST_F(DbLayerTest, VerifyPassword_NoAccountRow)
{
    EXPECT_FALSE(db_verify_password("9999", "pass"));
}

TEST_F(DbLayerTest, VerifyPassword_QueryFails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_FALSE(db_verify_password("1", "pass"));
}

// 暗码含单引号：替换为空格后才比对（与写入侧同口径）
TEST_F(DbLayerTest, VerifyPassword_EscapesQuote)
{
    PresetLegacyVerifyCredential();
    DbResultSet rs = MockDatabase::MakeSingleRow({"u"});
    s_mockDb->SetQueryResultMatching("cc_verifypass=OLD_PASSWORD('a b')", rs);
    EXPECT_TRUE(db_verify_password("1", "a'b"));
}

// ====================================================================
// SqlAccount.cpp: db_authenticate_account（登录口主密码校验）
// ====================================================================

// 哈希行 + 口令匹配 → 通过，且不产生任何写操作
TEST_F(DbLayerTest, AuthenticateAccount_HashedMatch)
{
    PresetHashedLoginCredential("pass1234");
    EXPECT_TRUE(db_authenticate_account("1001", "pass1234"));
    EXPECT_FALSE(s_mockDb->ExecutedContaining("update"))
        << "哈希行不存在迁移写";
}

TEST_F(DbLayerTest, AuthenticateAccount_HashedMismatch)
{
    PresetHashedLoginCredential("pass1234");
    EXPECT_FALSE(db_authenticate_account("1001", "wrongpass"));
}

// 哈希行对规范化敏感：含引号的入参剥引号后才能命中
TEST_F(DbLayerTest, AuthenticateAccount_NormalizesQuotesBeforeHashing)
{
    PresetHashedLoginCredential("abcd");
    EXPECT_TRUE(db_authenticate_account("1001", "ab'cd"));
    EXPECT_FALSE(db_authenticate_account("1001", "ab'cde"));
}

// 历史明文行：等值比对通过后原地迁移（明文列清空、盐与哈希写入）
TEST_F(DbLayerTest, AuthenticateAccount_LegacyPlaintextMigrates)
{
    PresetLegacyLoginCredential("oldpass");
    EXPECT_TRUE(db_authenticate_account("1001", "oldpass"));

    std::string sql = s_mockDb->GetLastSql();
    EXPECT_NE(sql.find("update jianghudb set cc_passwd=''"), std::string::npos)
        << "迁移必须清空明文列";
    EXPECT_TRUE(credential_sql::matches(sql, "cc_passwd", "oldpass"));
    EXPECT_FALSE(s_mockDb->ExecutedContaining("oldpass"))
        << "明文只作比对来源，不回写";
}

TEST_F(DbLayerTest, AuthenticateAccount_LegacyPlaintextMismatch)
{
    PresetLegacyLoginCredential("oldpass");
    EXPECT_FALSE(db_authenticate_account("1001", "wrongpass"));
    EXPECT_FALSE(s_mockDb->ExecutedContaining("update")) << "比对不过不得迁移";
}

// 凭据两列皆空（迁移后的账号 / 从未设过口令）：空口令也不得放行——
// 明文列迁移后恒为空串，若仍参与等值比对，空口令就能顶替真口令
TEST_F(DbLayerTest, AuthenticateAccount_EmptyCredentialAlwaysDenied)
{
    PresetLegacyLoginCredential("");
    EXPECT_FALSE(db_authenticate_account("1001", ""));
    EXPECT_FALSE(db_authenticate_account("1001", "whatever"));
    EXPECT_FALSE(s_mockDb->ExecutedContaining("update"));
}

// 空口令的硬拒绝：即使库里存着「空口令的哈希」也不得放行——哈希比对本身
// 会命中空入参，这是空口令唯一能通过认证的通道（旧版本可派生空口令时
// 留下的历史行即属此类）
TEST_F(DbLayerTest, AuthenticateAccount_EmptyPasswordDeniedEvenWhenHashMatches)
{
    uint8_t salt_bytes[CRYPTO_SALT_LEN];
    memset(salt_bytes, 0x5a, sizeof(salt_bytes));
    uint8_t derived[CRYPTO_HASH_LEN];
    ASSERT_TRUE(pbkdf2_hmac_sha256("", salt_bytes, sizeof(salt_bytes),
                                   PBKDF2_ITERATIONS, derived,
                                   sizeof(derived)));
    s_mockDb->SetQueryResultMatching(
        "select cc_passwd, cc_passwd_salt, cc_passwd_hash",
        MockDatabase::MakeSingleRow(
            {"", base64_encode(salt_bytes, sizeof(salt_bytes)),
             base64_encode(derived, sizeof(derived))}));

    EXPECT_FALSE(db_authenticate_account("1001", ""))
        << "空口令不得通过认证，即使哈希对得上";
    EXPECT_FALSE(s_mockDb->ExecutedContaining("update"));
}

// 账号不存在（首查无行）→ false，且不落任何写操作
TEST_F(DbLayerTest, AuthenticateAccount_NoAccountRow)
{
    EXPECT_FALSE(db_authenticate_account("9999", "pass1234"));
    EXPECT_FALSE(s_mockDb->ExecutedContaining("update"));
}

TEST_F(DbLayerTest, AuthenticateAccount_QueryFails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_FALSE(db_authenticate_account("1001", "pass1234"));
}

// 迁移写失败不阻断登录：口令本身已验证通过，下次登录会再试一次迁移
TEST_F(DbLayerTest, AuthenticateAccount_MigrationExecuteFailsStillPasses)
{
    PresetLegacyLoginCredential("oldpass");
    s_mockDb->SetExecuteErrorCode(1);
    EXPECT_TRUE(db_authenticate_account("1001", "oldpass"));
    s_mockDb->SetExecuteErrorCode(0);
}

// DB 异常不得穿透到登录口：认证层自己兜住并按失败返回
TEST_F(DbLayerTest, AuthenticateAccount_DbExceptionDoesNotEscape)
{
    ThrowingDatabase boom;
    boom.throwOnQuery = true;
    g_db              = &boom;

    EXPECT_FALSE(db_authenticate_account("1001", "pass1234"));

    g_db = s_mockDb;  // 恢复 fixture mock（EXPECT 非致命 → 必达）
}

// --- SqlAccount.cpp: 认证失败日志不带口令 ---

// 认证失败是 INFO 级：由登录方输入触发、可被同一客户端反复重试，ERROR 行会经
// 日志监控外发到飞书与分析链路，重试会把告警通道刷爆。两个失败分支——账号行
// 缺失、凭据不符——都只记掩码，且都不落 ERROR 行。
// 断言取本次调用新增的日志增量：整文件里还有同一次运行中其他用例的行，
// 直接 find 会把别人的输出算进来。
static const char kAuthLogProbePass[] = "probe_pw_must_not_be_logged";

TEST_F(DbLayerTest, AuthenticateAccount_NoAccountRowKeepsPasswordOutOfLog)
{
    const std::string before = read_log_content();

    EXPECT_FALSE(db_authenticate_account("424242", kAuthLogProbePass));

    const std::string added = read_log_content().substr(before.size());
    EXPECT_NE(added.find("store null"), std::string::npos)
        << "账号行缺失分支没执行，本用例的断言落空: " << added;
    EXPECT_NE(added.find("[INFO  ]"), std::string::npos)
        << "账号行缺失不是 INFO 级: " << added;
    EXPECT_EQ(added.find("[ERROR ]"), std::string::npos)
        << "账号行缺失落了 ERROR 行: " << added;
    EXPECT_EQ(added.find(kAuthLogProbePass), std::string::npos)
        << "认证失败把失败尝试的口令写进了日志";
}

TEST_F(DbLayerTest, AuthenticateAccount_CredentialMismatchKeepsPasswordOutOfLog)
{
    PresetHashedLoginCredential("realpass1");
    const std::string before = read_log_content();

    EXPECT_FALSE(db_authenticate_account("1001", kAuthLogProbePass));

    const std::string added = read_log_content().substr(before.size());
    EXPECT_NE(added.find("store null"), std::string::npos)
        << "凭据不符分支没执行，本用例的断言落空: " << added;
    EXPECT_NE(added.find("[INFO  ]"), std::string::npos)
        << "凭据不符不是 INFO 级: " << added;
    EXPECT_EQ(added.find("[ERROR ]"), std::string::npos)
        << "凭据不符落了 ERROR 行: " << added;
    EXPECT_EQ(added.find(kAuthLogProbePass), std::string::npos)
        << "认证失败把失败尝试的口令写进了日志";
}

// 空口令拒绝同属认证失败：记 INFO，不落 ERROR
TEST_F(DbLayerTest, AuthenticateAccount_EmptyPasswordRejectedLoggedAtInfo)
{
    const std::string before = read_log_content();

    EXPECT_FALSE(db_authenticate_account("1001", ""));

    const std::string added = read_log_content().substr(before.size());
    EXPECT_NE(added.find("empty password rejected"), std::string::npos)
        << "空口令分支没执行，本用例的断言落空: " << added;
    EXPECT_NE(added.find("[INFO  ]"), std::string::npos)
        << "空口令拒绝不是 INFO 级: " << added;
    EXPECT_EQ(added.find("[ERROR ]"), std::string::npos)
        << "空口令拒绝落了 ERROR 行: " << added;
}

// 暗码历史行迁移写失败：校验结论不变（已通过），只记日志
TEST_F(DbLayerTest, VerifyPassword_MigrationExecuteFailsStillPasses)
{
    PresetLegacyVerifyCredential();
    DbResultSet rs = MockDatabase::MakeSingleRow({"u"});
    s_mockDb->SetQueryResultMatching("cc_verifypass=OLD_PASSWORD('pass')", rs);
    s_mockDb->SetExecuteErrorCode(1);

    EXPECT_TRUE(db_verify_password("1", "pass"));
    s_mockDb->SetExecuteErrorCode(0);
}

// --- SqlAccount.cpp: query/execute 失败路径 ---

TEST_F(DbLayerTest, ChangePassword_ExecuteFails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_FALSE(db_change_password("1", "new"));
}

TEST_F(DbLayerTest, ChangeVerifyPassword_ExecuteFails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_FALSE(db_change_verify_password("1", "new"));
}

TEST_F(DbLayerTest, SetOnlineFlag_ExecuteFails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_FALSE(db_set_online_flag("1", 1));
}

TEST_F(DbLayerTest, QueryServer_EmptyResult)
{
    EXPECT_EQ(db_query_server("1"), -1);
}

TEST_F(DbLayerTest, QueryServer_RowsEmpty)
{
    // 返回一行但 columns 为空
    DbResultSet rs;
    DbRow row;  // columns 为空
    rs.rows.push_back(row);
    s_mockDb->SetQueryResult("select cc_server from jianghudb where cc_id = 1",
                             rs);
    EXPECT_EQ(db_query_server("1"), -1);
}

TEST_F(DbLayerTest, QueryFreeze_ExecuteFails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_EQ(db_query_freeze("1"), 1);  // 失败返回1
}

TEST_F(DbLayerTest, QueryFreeze_EmptyResult)
{
    EXPECT_EQ(db_query_freeze("1"), 1);
}

TEST_F(DbLayerTest, QueryFreeze_RowsEmpty)
{
    DbResultSet rs;
    DbRow row;
    rs.rows.push_back(row);
    s_mockDb->SetQueryResult("select cc_freeze from jianghudb where cc_id=1",
                             rs);
    EXPECT_EQ(db_query_freeze("1"), 1);
}

TEST_F(DbLayerTest, SetFreeze_ExecuteFails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_FALSE(db_set_freeze("1", 1));
}

// --- SqlAccount.cpp: 频道/社交错误路径 ---

TEST_F(DbLayerTest, QueryRecruit_Fails)
{
    s_mockDb->SetShouldFail(true);
    DbResultSet result;
    EXPECT_FALSE(db_query_recruit("1", result));
}

TEST_F(DbLayerTest, UpdateRecruit_QueryFails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_FALSE(db_update_recruit("1", "2", "name", 100, 1));
}

TEST_F(DbLayerTest, UpdateRecruit_ExecuteFails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_FALSE(db_update_recruit("1", "2", "name", 100, 1));
}

TEST_F(DbLayerTest, QueryRelative_Fails)
{
    s_mockDb->SetShouldFail(true);
    long p = 0;
    int r  = 0;
    EXPECT_FALSE(db_query_relative("1", "2", p, r));
}

TEST_F(DbLayerTest, QueryRelative_RowsEmptyColumns)
{
    DbResultSet rs;
    DbRow row;  // columns 为空
    rs.rows.push_back(row);
    s_mockDb->SetQueryResult(
        "select cc_point, cc_relative from relative where cc_id=1 "
        "and cc_other=2",
        rs);
    long p = 0;
    int r  = 0;
    EXPECT_FALSE(db_query_relative("1", "2", p, r));
}

TEST_F(DbLayerTest, UpdateRelative_QueryFails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_FALSE(db_update_relative("1", "2", 100, 1));
}

TEST_F(DbLayerTest, UpdateRelative_Insert_WithFlag)
{
    EXPECT_TRUE(db_update_relative("1", "2", 100, 1));
    std::string sql = s_mockDb->GetLastSql();
    EXPECT_NE(sql.find("insert"), std::string::npos);
}

TEST_F(DbLayerTest, UpdateRelative_Update_NoFlag)
{
    DbResultSet rs = MockDatabase::MakeSingleRow({"100"});
    s_mockDb->SetQueryResult(
        "select cc_point from relative where cc_id=1 and cc_other=2", rs);
    EXPECT_TRUE(db_update_relative("1", "2", 200, -1));
    std::string sql = s_mockDb->GetLastSql();
    EXPECT_NE(sql.find("update"), std::string::npos);
}

TEST_F(DbLayerTest, UpdateRelative_ExecuteFails)
{
    s_mockDb->SetShouldFail(true);
    EXPECT_FALSE(db_update_relative("1", "2", 100, 1));
}

// --- SqlContainer.cpp: 补充边界 ---

TEST_F(DbLayerTest, SaveContainer_NullDb)
{
    g_db = nullptr;
    EXPECT_FALSE(db_save_container("t_item", "x", "y", "z", false));
    // 恢复
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, LoadContainer_NullDb)
{
    g_db = nullptr;
    std::string data;
    EXPECT_EQ(DbLoadResult::Error, db_load_container("t_item", "x", data));
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, DeleteContainer_NullDb)
{
    g_db = nullptr;
    EXPECT_FALSE(db_delete_container("t_item", "x"));
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, LockContainer_NullDb)
{
    g_db   = nullptr;
    int cl = 0;
    EXPECT_FALSE(db_lock_container("t_item", "x", 1, cl));
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, SaveObject_NullDb)
{
    g_db = nullptr;
    EXPECT_FALSE(db_save_container("t_item", "1_0", "x", "y", false));
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, LoadObject_NullDb)
{
    g_db = nullptr;
    std::string data;
    EXPECT_EQ(DbLoadResult::Error, db_load_container("t_item", "1_0", data));
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, LoadRoomBoxes_NullDb)
{
    g_db = nullptr;
    std::string data;
    EXPECT_EQ(DbLoadResult::Error, db_load_container("t_box", "x_0", data));
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, LoadContainer_ColumnsEmpty)
{
    // 返回一行但 columns 为空
    DbResultSet rs;
    DbRow row;
    rs.rows.push_back(row);
    s_mockDb->SetQueryResult("select obj_data from t_item where obj_id='x'",
                             rs);
    std::string data;
    EXPECT_EQ(DbLoadResult::NotFound, db_load_container("t_item", "x", data));
}

TEST_F(DbLayerTest, LoadContainer_DataEmpty)
{
    // 返回一行但数据为空字符串
    DbResultSet rs = MockDatabase::MakeSingleRow({""});
    s_mockDb->SetQueryResult("select obj_data from t_item where obj_id='x'",
                             rs);
    std::string data;
    EXPECT_EQ(DbLoadResult::NotFound, db_load_container("t_item", "x", data));
}

TEST_F(DbLayerTest, LockContainer_RowsEmpty)
{
    DbResultSet rs;
    DbRow row;
    rs.rows.push_back(row);
    s_mockDb->SetQueryResult("select obj_lock from t_item where obj_id='x'",
                             rs);
    int cl = 0;
    EXPECT_FALSE(db_lock_container("t_item", "x", 1, cl));
}

TEST_F(DbLayerTest, LockContainer_DataEmpty)
{
    DbResultSet rs = MockDatabase::MakeSingleRow({""});
    s_mockDb->SetQueryResult("select obj_lock from t_item where obj_id='x'",
                             rs);
    int cl = 0;
    EXPECT_FALSE(db_lock_container("t_item", "x", 1, cl));
}

TEST_F(DbLayerTest, LoadObject_TooFewColumns)
{
    // 容器接口只读 obj_data 一列：行缺列（0 列）不可加载
    DbResultSet rs;
    rs.rows.push_back(DbRow());
    s_mockDb->SetQueryResult("select obj_data from t_item where obj_id='1_0'",
                             rs);
    std::string data;
    EXPECT_EQ(DbLoadResult::NotFound, db_load_container("t_item", "1_0", data));

    // 列存在但数据为空同样不可加载
    DbResultSet emptyVal = MockDatabase::MakeSingleRow({""});
    s_mockDb->SetQueryResult("select obj_data from t_item where obj_id='2_0'",
                             emptyVal);
    EXPECT_EQ(DbLoadResult::NotFound, db_load_container("t_item", "2_0", data));
}

TEST_F(DbLayerTest, LoadRoomBoxes_RowEmptyColumns)
{
    DbResultSet rs;
    DbRow row;
    rs.rows.push_back(row);
    std::string data;
    EXPECT_EQ(DbLoadResult::NotFound, db_load_container("t_box", "x_0", data));
}

// --- SqlAccount.cpp: NullDb 路径 ---

TEST_F(DbLayerTest, VerifyPassword_NullDb)
{
    g_db = nullptr;
    EXPECT_FALSE(db_verify_password("1", "pass"));
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, ChangePassword_NullDb)
{
    g_db = nullptr;
    EXPECT_FALSE(db_change_password("1", "pass"));
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, ChangeVerifyPassword_NullDb)
{
    g_db = nullptr;
    EXPECT_FALSE(db_change_verify_password("1", "pass"));
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, SetOnlineFlag_NullDb)
{
    g_db = nullptr;
    EXPECT_FALSE(db_set_online_flag("1", 1));
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, QueryServer_NullDb)
{
    g_db = nullptr;
    EXPECT_EQ(db_query_server("1"), -1);
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, QueryFreeze_NullDb)
{
    g_db = nullptr;
    EXPECT_EQ(db_query_freeze("1"), 1);
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, SetFreeze_NullDb)
{
    g_db = nullptr;
    EXPECT_FALSE(db_set_freeze("1", 1));
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, QueryRecruit_NullDb)
{
    g_db = nullptr;
    DbResultSet r;
    EXPECT_FALSE(db_query_recruit("1", r));
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, UpdateRecruit_NullDb)
{
    g_db = nullptr;
    EXPECT_FALSE(db_update_recruit("1", "2", "n", 0, 0));
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, QueryRelative_NullDb)
{
    g_db = nullptr;
    long p;
    int r;
    EXPECT_FALSE(db_query_relative("1", "2", p, r));
    g_db = s_mockDb;
}

TEST_F(DbLayerTest, UpdateRelative_NullDb)
{
    g_db = nullptr;
    EXPECT_FALSE(db_update_relative("1", "2", 100, 1));
    g_db = s_mockDb;
}

// ====================================================================
// SqlRank.cpp — paihangbang
// ====================================================================

// paihangbang 返回值契约：query 失败 -> 0；成功（含空结果/有行） -> 1。
// 空结果是合法空榜，不是 store 失败（生产曾因返回值反转把成功当失败上报）。
TEST_F(DbLayerTest, Paihangbang_QueryFails_ReturnsZero)
{
    s_mockDb->SetShouldFail(true);
    CContainer me;
    EXPECT_EQ(0, paihangbang(&me));
}

TEST_F(DbLayerTest, Paihangbang_EmptyBoard_ReturnsOne)
{
    CContainer me;
    EXPECT_EQ(1, paihangbang(&me));
    // 空榜不应发出任何 SELECT 之外的写操作
    EXPECT_FALSE(s_mockDb->ExecutedContaining("insert"));
}

TEST_F(DbLayerTest, Paihangbang_WithRows_ReturnsOne)
{
    DbResultSet rs
        = MockDatabase::MakeSingleRow({"1001", "张三", "华山", "600000"});
    s_mockDb->SetQueryResultMatching("from jianghudb", rs);
    CContainer me;
    EXPECT_EQ(1, paihangbang(&me));
}

// ====================================================================
// IDatabase.h 的两个内联适配体（经 MockDatabase 虚分发到基类实现）
// ====================================================================

TEST_F(DbLayerTest, IDatabase_CreateTable_DelegatesToExecute)
{
    EXPECT_EQ(0, s_mockDb->create_table("create table t_probe (id int)"));
    EXPECT_TRUE(s_mockDb->ExecutedContaining("create table t_probe"))
        << "create_table 直通 execute，DDL 原样入执行流";

    s_mockDb->SetShouldFail(true);
    EXPECT_NE(0, s_mockDb->create_table("create table t_probe2 (id int)"))
        << "失败码原样透传";
}

TEST_F(DbLayerTest, IDatabase_SetCharset_IssuesSetNames)
{
    EXPECT_EQ(0, s_mockDb->set_charset("utf8"));
    EXPECT_EQ("set names 'utf8'", s_mockDb->GetLastSql())
        << "字符集适配体拼出 set names 语句";

    s_mockDb->SetShouldFail(true);
    EXPECT_NE(0, s_mockDb->set_charset("gbk"))
        << "失败码原样透传（mock 失败路径不落 SQL 记录）";
}

// ====================================================================
// SqlAccount.cpp 异常面：11 个函数的 catch(...) + 2 个 execute 失败支
//   ThrowingDatabase 双开关让首个 db 调用抛出 → 捕获路径必达
// ====================================================================

TEST_F(DbLayerTest, AccountDbFunctionsSurviveDbExceptions)
{
    ThrowingDatabase tdb;
    tdb.throwOnQuery   = true;
    tdb.throwOnExecute = true;
    g_db               = &tdb;

    DbResultSet rs;
    long point = 0;
    int rel    = 0;

    EXPECT_FALSE(db_verify_password("10001", "pw")) << "catch → false(48-49)";
    EXPECT_FALSE(db_change_password("10001", "npw")) << "catch → false(65-66)";
    EXPECT_FALSE(db_change_verify_password("10001", "nvw"))
        << "catch → false(84-85)";
    EXPECT_FALSE(db_set_online_flag("10001", 1)) << "catch → false(105-106)";
    EXPECT_EQ(-1, db_query_server("10001")) << "catch → -1(132-133)";
    EXPECT_EQ(1, db_query_freeze("10001")) << "catch → 1(159-160)";
    EXPECT_FALSE(db_set_freeze("10001", 1)) << "catch → false(176-177)";
    EXPECT_FALSE(db_query_recruit("20001", rs)) << "catch → false(202-203)";
    EXPECT_FALSE(db_update_recruit("20001", "30001", "弟子", 10, 0))
        << "catch → false(247-248)";
    EXPECT_FALSE(db_query_relative("10001", "10002", point, rel))
        << "catch → false(278-279)";
    EXPECT_FALSE(db_update_relative("10001", "10002", 10, 1))
        << "catch → false(337-338)";

    g_db = s_mockDb;  // 恢复 fixture mock（EXPECT 非致命 → 必达）
}

TEST_F(DbLayerTest, AccountUpdateExecuteFailureLogs)
{
    s_mockDb->SetExecuteErrorCode(1);  // execute 失败、query 正常

    EXPECT_FALSE(db_update_recruit("20002", "30002", "门徒", 20, 0))
        << "execute 失败 → LOG + false(242-243)";
    EXPECT_FALSE(db_update_relative("10003", "10004", 20, 0))
        << "execute 失败 → LOG + false(332-333)";
}

// ====================================================================
// SqlContainer 深路：7 个 catch(...) 未知异常支(65-66 … 294-295)
// ====================================================================
TEST_F(DbLayerTest, SqlContainer_AllUnknownExceptionCatches)
{
    // 一抛即炸的 DB：try 内首个 db 调用抛 → 逐函数落 catch(...)
    ThrowingDatabase boom;
    boom.throwOnExecute = true;
    boom.throwOnQuery   = true;
    IDatabase* saved    = g_db;
    g_db                = &boom;

    std::string data;
    std::string base;
    int cl = 0;
    std::vector<std::string> boxes;

    EXPECT_FALSE(db_save_container("t", "i1", "n", "d", false))
        << "save_container catch(65-66)";
    EXPECT_FALSE(db_save_container("t", "i1", "n", "d", true))
        << "update 支同样落 catch";
    EXPECT_EQ(DbLoadResult::Error, db_load_container("t", "i1", data))
        << "load_container catch(95-96)";
    EXPECT_FALSE(db_delete_container("t", "i1"))
        << "delete_container catch(115-116)";
    EXPECT_FALSE(db_lock_container("t", "i1", 1, cl))
        << "lock_container catch(163-164)";
    EXPECT_FALSE(db_save_container("t_item", "1_0", "x", "y", false))
        << "save_object catch(227-228)";
    EXPECT_EQ(DbLoadResult::Error, db_load_container("t_item", "1_0", data))
        << "load_object catch(259-260)";
    EXPECT_EQ(DbLoadResult::Error, db_load_container("t_box", "r_0", data))
        << "load_room_boxes catch(294-295)";

    g_db = saved;
}

// ====================================================================
// SqlContainer 深路：execute/query 失败支(157-159,222-223,247-248,283-284)
// ====================================================================
TEST_F(DbLayerTest, SqlContainer_ExecuteAndQueryFailBranches)
{
    // lock：query 成功（预置行）→ execute 失败(157-159)
    DbResultSet rs = MockDatabase::MakeSingleRow({"0"});
    s_mockDb->SetQueryResult(
        "select obj_lock from t_item where obj_id='chest_01'", rs);
    s_mockDb->SetExecuteErrorCode(1);
    int cl = -1;
    EXPECT_FALSE(db_lock_container("t_item", "chest_01", 1, cl))
        << "lock execute 失败(157-159)";

    // save_container：无预置 → insert 路径 → execute 失败(222-223)
    EXPECT_FALSE(db_save_container("t_item", "1001_0", "sword", "data", false))
        << "save_container execute 失败(222-223)";
    s_mockDb->SetExecuteErrorCode(0);

    // load_container / load_room_boxes：首个 query 失败(247-248,283-284)
    s_mockDb->SetShouldFail(true);
    std::string base, data;
    EXPECT_EQ(DbLoadResult::Error, db_load_container("t_item", "1001_0", base))
        << "load_container query 失败(247-248)";
    std::vector<std::string> boxes;
    EXPECT_EQ(DbLoadResult::Error, db_load_container("t_box", "road1_0", data))
        << "load_room_boxes query 失败(283-284)";
}

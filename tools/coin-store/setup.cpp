// SPDX-License-Identifier: GPL-3.0-or-later
// Only this operator tool can create a local PostgreSQL ledger. The game
// process can request bounded, additive field updates after this bootstrap.
#include "files.hpp"
#include "local_admin.hpp"
#include "../../native/csol/server/persistence/runtime_config.hpp"
#include "../../native/csol/server/persistence/scenario_fields.hpp"
#include <libpq-fe.h>
#include <cstdio>
#include <memory>
#include <utility>
#include "coin_schema.inc"

namespace coins {
using namespace csol::persistence;
using Result = std::unique_ptr<PGresult, decltype(&PQclear)>;
using Connection = std::unique_ptr<PGconn, decltype(&PQfinish)>;
constexpr char RoleConflict[] = "Existing database or role is not owned by this installation. Nothing was reset.";
constexpr char VerifyError[] = "Coin ledger verification failed. Check the private folder, PostgreSQL port, SCRAM and permissions.";

struct LoginError : std::runtime_error { using std::runtime_error::runtime_error; };

Connection Connect(const char* db, const char* user, const std::string& port, const char* password, const char* passfile)
{
    const char* keys[]{"hostaddr", "host", "port", "dbname", "user", "password", "passfile",
        "require_auth", "sslmode", "gssencmode", "connect_timeout", "application_name", "options", nullptr};
    const char* values[]{"127.0.0.1", "127.0.0.1", port.c_str(), db, user, password, passfile,
        "scram-sha-256", "disable", "disable", "5", "BingSangCoinSetup",
        "-c search_path=pg_catalog -c statement_timeout=30000 -c lock_timeout=5000", nullptr};
    Connection c(PQconnectdbParams(keys, values, 0), PQfinish);
    if (!c || PQstatus(c.get()) != CONNECTION_OK || !PQconnectionUsedPassword(c.get()))
        throw LoginError("Cannot log in to local PostgreSQL. Check the service, port, login and SCRAM-SHA-256 authentication.");
    PQsetNoticeProcessor(c.get(), [](void*, const char*) {}, nullptr);
    Require(PQserverVersion(c.get()) >= 180000, "PostgreSQL 18 or later required.");
    return c;
}

Result Run(PGconn* db, const char* sql, ExecStatusType expected = PGRES_COMMAND_OK)
{
    Result result(PQexec(db, sql), PQclear);
    if (!result || PQresultStatus(result.get()) != expected)
    {
        const char* state = result ? PQresultErrorField(result.get(), PG_DIAG_SQLSTATE) : nullptr;
        if (state) std::fprintf(stderr, "PostgreSQL SQLSTATE %.5s\n", state);
        throw std::runtime_error("Database operation failed. No database, role or balance was removed.");
    }
    return result;
}

std::string Scalar(PGconn* db, const char* sql)
{
    auto r = Run(db, sql, PGRES_TUPLES_OK);
    Require(PQntuples(r.get()) == 1 && PQnfields(r.get()) == 1 && !PQgetisnull(r.get(), 0, 0),
        "Unexpected database result.");
    return PQgetvalue(r.get(), 0, 0);
}

constexpr char MissingFields[] =
    "SELECT to_regprocedure('goldcraft_inventory.scenario_fields(uuid,text[],boolean)') IS NULL";

void PreviewFields(PGconn* db, const std::string& ledger)
{
    const char* args[]{ledger.c_str(), ScenarioFields, "false"};
    Result result(PQexecParams(db, VerifyFields, 3, nullptr, args, nullptr, nullptr, 0), PQclear);
    Require(result && PQresultStatus(result.get()) == PGRES_TUPLES_OK && PQntuples(result.get()) == 1 &&
        PQnfields(result.get()) == 1 && !PQgetisnull(result.get(), 0, 0) &&
        std::string_view(PQgetvalue(result.get(), 0, 0)) == "t", VerifyError);
}

constexpr char UnknownDebit[] =
    "Unrecognized coin functions, event constraints or refund index. Preserve this ledger for operator review.";

// Inspect the two entry points as the restricted login. An index name alone
// can't distinguish partial upgrades from a ledger that actually accepts 5/6.
bool DebitReady(PGconn* db)
{
    auto functions = Run(db, R"SQL(
        SELECT proname, encode(sha256(convert_to(replace(prosrc,chr(13),''),'UTF8')),'hex')
        FROM pg_proc p
        WHERE p.oid IN (
            to_regprocedure('goldcraft_inventory.apply(uuid,uuid,bigint,smallint,text,bigint,uuid)'),
            to_regprocedure('goldcraft_inventory.scenario_apply(uuid,uuid,bigint,smallint,text,bigint,uuid)'))
          AND p.proowner='bingsang_coins_owner'::regrole AND p.prosecdef
          AND p.proconfig=ARRAY['search_path=pg_catalog'] AND p.prolang=(SELECT oid FROM pg_language WHERE lanname='plpgsql')
          AND has_function_privilege('bingsang_coins_game',p.oid,'EXECUTE')=(p.proname='scenario_apply')
          AND NOT EXISTS (SELECT FROM aclexplode(coalesce(p.proacl,acldefault('f',p.proowner))) a
                          WHERE a.grantee=0 AND a.privilege_type='EXECUTE')
        ORDER BY proname COLLATE "C"
    )SQL", PGRES_TUPLES_OK);
    Require(PQntuples(functions.get()) == 2, UnknownDebit);
    const std::string_view apply = PQgetvalue(functions.get(), 0, 1);
    const std::string_view wrapper = PQgetvalue(functions.get(), 1, 1);
    Require((apply == OldApply || apply == CurrentApply) &&
        (wrapper == OldWrapper || wrapper == CurrentWrapper), UnknownDebit);

    const auto checks = Scalar(db, R"SQL(
        WITH rules AS (
            SELECT conname, pg_get_expr(conbin,conrelid) AS expression
            FROM pg_constraint WHERE conrelid='goldcraft_inventory.event'::regclass
                AND contype='c' AND convalidated AND conenforced
        )
        SELECT CASE
            WHEN op.expression='((operation >= 1) AND (operation <= 4))'
             AND ref.expression='((operation = 4) = (reference IS NOT NULL))' THEN 'old'
            WHEN op.expression='((operation >= 1) AND (operation <= 6))'
             AND ref.expression=$rule$(((operation = ANY (ARRAY[4, 6])) = (reference IS NOT NULL)) AND ((operation <> ALL (ARRAY[5, 6])) OR (asset = ''::text)))$rule$ THEN 'current'
            ELSE 'unknown' END
        FROM rules op, rules ref WHERE op.conname='event_operation_check' AND ref.conname='event_check'
    )SQL");
    Require(checks == "old" || checks == "current", UnknownDebit);
    const auto index = Scalar(db, R"SQL(
        SELECT CASE WHEN to_regclass('goldcraft_inventory.one_coin_refund_per_debit') IS NULL THEN 'missing'
            WHEN EXISTS (
                SELECT FROM pg_index i WHERE i.indexrelid=to_regclass('goldcraft_inventory.one_coin_refund_per_debit')
                  AND i.indrelid='goldcraft_inventory.event'::regclass
                  AND i.indisunique AND i.indisvalid AND i.indisready AND i.indislive
                  AND i.indnkeyatts=1 AND pg_get_indexdef(i.indexrelid,1,true)='reference'
                  AND pg_get_expr(i.indpred,i.indrelid)=$rule$((operation = 6) AND (outcome = 'applied'::text))$rule$
            ) THEN 'current' ELSE 'unknown' END
    )SQL");
    Require(index != "unknown", UnknownDebit);
    return apply == CurrentApply && wrapper == CurrentWrapper && checks == "current" && index == "current";
}

bool Check(const fs::path& root, const fs::path& dir, bool detectLegacy = false, std::string* existingPort = nullptr)
{
    const std::array resources{root / L"cs/cstrike", root / L"cs/cstrike_downloads", root / L"cs/launcher-public"};
    Configuration cfg;
    std::string reason;
    Require(LoadLocalCoins(dir, resources, cfg, reason), VerifyError);
    auto login = Connect(CoinDatabase, CoinUser, cfg.database.localPort, nullptr, cfg.database.localPassfile.c_str());
    if (existingPort) *existingPort = cfg.database.localPort;
    Run(login.get(), "BEGIN READ ONLY");
    Require(Scalar(login.get(), R"SQL(
        SELECT current_user='bingsang_coins_game'
        AND NOT (rolsuper OR rolcreatedb OR rolcreaterole OR rolreplication OR rolbypassrls)
        AND NOT EXISTS (SELECT FROM pg_auth_members WHERE member=r.oid)
        AND NOT has_database_privilege(current_database(),'CREATE,TEMP')
        AND NOT has_schema_privilege('goldcraft_inventory','CREATE')
        AND NOT has_table_privilege('goldcraft_inventory.schema_version','INSERT,UPDATE,DELETE,TRUNCATE,SELECT')
        AND NOT has_table_privilege('goldcraft_inventory.account','INSERT,UPDATE,DELETE,TRUNCATE,SELECT')
        AND NOT has_table_privilege('goldcraft_inventory.item','INSERT,UPDATE,DELETE,TRUNCATE,SELECT')
        AND NOT has_table_privilege('goldcraft_inventory.event','INSERT,UPDATE,DELETE,TRUNCATE,SELECT')
        AND NOT has_function_privilege('goldcraft_inventory.apply(uuid,uuid,bigint,smallint,text,bigint,uuid)','EXECUTE')
        AND has_function_privilege('goldcraft_inventory.coin_apply(uuid,uuid,bigint,smallint,text,bigint,uuid)','EXECUTE')
        FROM pg_roles r WHERE rolname=current_user
    )SQL") == "t", "The game login is not restricted to the coin functions.");
    Require(Scalar(login.get(), "SELECT goldcraft_inventory.coin_ledger()") == cfg.database.ledger.Text(), VerifyError);
    if (detectLegacy && Scalar(login.get(), "SELECT to_regprocedure('goldcraft_inventory.scenario_ledger()') IS NULL") == "t")
        return false;
    Require(Scalar(login.get(), "SELECT has_function_privilege("
        "'goldcraft_inventory.scenario_apply(uuid,uuid,bigint,smallint,text,bigint,uuid)','EXECUTE')") == "t", VerifyError);
    Require(Scalar(login.get(), "SELECT goldcraft_inventory.scenario_ledger()") == cfg.database.ledger.Text(), VerifyError);
    if (detectLegacy && Scalar(login.get(), MissingFields) == "t") return false;
    Require(Scalar(login.get(), R"SQL(
        SELECT p.proowner='bingsang_coins_owner'::regrole AND p.prosecdef
           AND has_function_privilege(current_user,p.oid,'EXECUTE')
           AND NOT EXISTS (SELECT FROM aclexplode(coalesce(p.proacl,acldefault('f',p.proowner))) a
               WHERE a.grantee=0 AND a.privilege_type='EXECUTE')
        FROM pg_proc p WHERE p.oid=to_regprocedure('goldcraft_inventory.scenario_fields(uuid,text[],boolean)')
    )SQL") == "t", VerifyError);
    PreviewFields(login.get(), cfg.database.ledger.Text());
    const bool ready = DebitReady(login.get());
    Run(login.get(), "COMMIT");
    if (detectLegacy && !ready) return false;
    Require(ready, VerifyError);
    std::puts("PostgreSQL ledger verified. Restricted coin debit, refund and scenario item access.");
    return true;
}

void Setup(const fs::path& root, std::string port, const std::string& user, bool fileLogin, bool remember, bool existingOnly)
{
    const auto dest = root / CoinDirectory;
    const bool upgrading = Exists(dest);
    Require(!existingOnly || upgrading, "Original coin folder missing. No new ledger was created.");
    const auto staging = root / L".bingsang-coins.installing";
    const auto stage = upgrading ? dest : staging;
    if (upgrading)
    {
        Require(!Exists(staging), "Conflicting setup folders. Preserve both and inspect before continuing.");
        std::string existingPort;
        if (Check(root, dest, true, &existingPort))
        {
            std::puts("Already configured. No changes.");
            return;
        }
        if (remember) port = existingPort;
        Require(port == existingPort, "Existing ledger uses a different port. No changes made.");
        std::puts("Existing ledger detected. Upgrading coin payments with the local PostgreSQL administrator.");
    }
    Require(fs::path((stage / L"pgpass.conf").string()) == stage / L"pgpass.conf",
        "The server path is not representable for libpq on this system.");
    Secret admin;
    LocalAdmin local(port, user);
    bool cached = remember && local.Read(admin);
    if (fileLogin)
        Require(std::getenv("PGPASSFILE") && *std::getenv("PGPASSFILE"), "A private administrator passfile is required.");
    else if (!cached)
        ReadPassword(admin);
    auto connect = [&](const char* db) {
        return Connect(db, user.c_str(), port, fileLogin ? nullptr : admin.text.c_str(),
            fileLogin ? std::getenv("PGPASSFILE") : nullptr);
    };
    Connection management(nullptr, PQfinish);
    try { management = connect("postgres"); }
    catch (const LoginError&)
    {
        DWORD mode{};
        if (!cached || !GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode)) throw;
        std::puts("Saved login unavailable. Enter the current administrator password to continue.");
        SecureZeroMemory(admin.text.data(), admin.text.size());
        admin.text.clear();
        ReadPassword(admin);
        cached = false;
        management = connect("postgres");
    }
    auto* db = management.get();
    Require(Scalar(db, "SELECT rolsuper FROM pg_roles WHERE rolname=current_user") == "t",
        "Installation and upgrade require the local PostgreSQL administrator.");
    Require(Scalar(db, "SELECT pg_try_advisory_lock(18241922,134)") == "t", "Coin setup is running elsewhere.");
    const auto cluster = Scalar(db, "SELECT system_identifier FROM pg_control_system()");
    const bool exists = Scalar(db, "SELECT EXISTS(SELECT FROM pg_database WHERE datname='bingsang_coins')") == "t";
    auto roles = Run(db, "SELECT rolname,coalesce(shobj_description(oid,'pg_authid'),''),"
        " NOT (rolsuper OR rolcreatedb OR rolcreaterole OR rolreplication OR rolbypassrls)"
        " AND rolcanlogin=(rolname='bingsang_coins_game')"
        " AND NOT EXISTS(SELECT FROM pg_auth_members WHERE member=r.oid OR roleid=r.oid)"
        " FROM pg_roles r WHERE rolname IN ('bingsang_coins_owner','bingsang_coins_game')", PGRES_TUPLES_OK);
    const bool resuming = Exists(stage);
    Require(resuming || (!exists && !PQntuples(roles.get())), RoleConflict);
    Require(!upgrading || (exists && PQntuples(roles.get()) == 2), RoleConflict);
    const auto idFile = stage / L"setup.id";
    const auto passFile = stage / L"pgpass.conf";
    const auto service = stage / L"pg_service.conf";
    const auto cfg = stage / L"config.json";
    if (!resuming)
    {
        PrivateDirectory(stage);
        SaveNew(idFile, RandomHex() + "\n" + cluster + "\n" + port + "\n");
    }
    const auto tag = Load(idFile);
    const auto id = tag.substr(0, 64);
    Require(tag == id + "\n" + cluster + "\n" + port + "\n" && id.size() == 64 &&
        id.find_first_not_of("0123456789abcdef") == id.npos, "Wrong cluster or setup identity. Nothing was changed.");
    const auto comment = "bingsang-coins:" + id;
    const auto count = PQntuples(roles.get());
    Require((count == 0 && !exists) || count == 2, RoleConflict);
    for (int i = 0; i < count; ++i)
        Require(comment == PQgetvalue(roles.get(), i, 1) && std::string_view(PQgetvalue(roles.get(), i, 2)) == "t",
            RoleConflict);
    if (exists)
        Require(Scalar(db, "SELECT pg_get_userbyid(datdba) FROM pg_database WHERE datname='bingsang_coins'")
            == "bingsang_coins_owner", RoleConflict);

    const auto prefix = "127.0.0.1:" + port + ":bingsang_coins:bingsang_coins_game:";
    if (!Exists(service)) SaveNew(service, LocalCoinService(port));
    Require(Load(service) == LocalCoinService(port), "Local service file changed.");
    if (!Exists(passFile))
    {
        Require(!count, "Original game passfile is required. No password was changed.");
        Secret generated;
        generated.text = prefix + RandomHex() + "\n";
        SaveNew(passFile, generated.text);
    }
    if (count == 0)
    {
        Secret pass;
        pass.text = Load(passFile);
        Require(pass.text.starts_with(prefix) && pass.text.size() == prefix.size() + 65 &&
            pass.text.back() == '\n', "Invalid private game passfile.");
        pass.text.pop_back();
        Require(pass.text.find_first_not_of("0123456789abcdef", prefix.size()) == pass.text.npos, "Invalid private game passfile.");
        Run(db, "BEGIN; SET LOCAL password_encryption='scram-sha-256';"
            "CREATE ROLE bingsang_coins_owner NOLOGIN NOSUPERUSER NOCREATEDB NOCREATEROLE NOINHERIT;"
            "CREATE ROLE bingsang_coins_game LOGIN NOSUPERUSER NOCREATEDB NOCREATEROLE NOINHERIT;");
        Result changed(PQchangePassword(db, CoinUser, pass.text.c_str() + prefix.size()), PQclear);
        Require(changed && PQresultStatus(changed.get()) == PGRES_COMMAND_OK, "Cannot set the restricted game password.");
        // Only the validated hex setup ID is interpolated, never a password or player string.
        Run(db, ("COMMENT ON ROLE bingsang_coins_owner IS '" + comment +
            "'; COMMENT ON ROLE bingsang_coins_game IS '" + comment + "'; COMMIT;").c_str());
    }
    if (!exists)
        Run(db, "CREATE DATABASE bingsang_coins OWNER bingsang_coins_owner TEMPLATE template0"
            " ENCODING 'UTF8' LC_COLLATE 'C' LC_CTYPE 'C' LOCALE_PROVIDER libc");
    auto target = connect(CoinDatabase);
    auto* ledger = target.get();
    Require(Scalar(ledger, "SELECT pg_get_userbyid(datdba) FROM pg_database WHERE datname=current_database()") ==
        "bingsang_coins_owner", RoleConflict);
    const bool empty = Scalar(ledger, "SELECT to_regnamespace('goldcraft_inventory') IS NULL") == "t";
    Require(!upgrading || !empty, RoleConflict);
    if (empty)
    {
        Require(Scalar(ledger, "SELECT NOT EXISTS(SELECT FROM pg_class WHERE relnamespace='public'::regnamespace)") == "t",
            RoleConflict);
        Run(ledger, "BEGIN; SET LOCAL ROLE bingsang_coins_owner;"
            "REVOKE ALL ON DATABASE bingsang_coins FROM PUBLIC;"
            "GRANT CONNECT ON DATABASE bingsang_coins TO bingsang_coins_game;"
            "REVOKE CREATE ON SCHEMA public FROM PUBLIC;");
        Run(ledger, CoinSchema);
        Run(ledger, CoinFields);
        Run(ledger, CoinDebit);
        Require(DebitReady(ledger), VerifyError);
        PreviewFields(ledger, Scalar(ledger, "SELECT goldcraft_inventory.scenario_ledger()"));
        Run(ledger, "COMMIT");
    }
    else
    {
        // This path also covers interrupted installs with a valid staging
        // identity. Do not migrate while any room still uses this database.
        Run(ledger, "BEGIN");
        Require(Scalar(ledger, "SELECT NOT EXISTS(SELECT FROM pg_stat_activity WHERE datname=current_database()"
            " AND pid<>pg_backend_pid() AND backend_type='client backend')") == "t",
            "Stop all servers and other clients using this coin database before upgrading.");
        Run(ledger, "SET LOCAL ROLE bingsang_coins_owner;"
            "LOCK TABLE goldcraft_inventory.event IN ACCESS EXCLUSIVE MODE NOWAIT;");
        Require(Scalar(ledger, "SELECT pg_get_userbyid(nspowner) FROM pg_namespace"
            " WHERE nspname='goldcraft_inventory'") == "bingsang_coins_owner", RoleConflict);
        const auto idBefore = Scalar(ledger, "SELECT goldcraft_inventory.coin_ledger()");
        Require(EventId::Parse(idBefore).has_value(), VerifyError);
        if (Exists(cfg))
        {
            Configuration old;
            std::string reason;
            const std::array resources{root / L"cs/cstrike", root / L"cs/cstrike_downloads", root / L"cs/launcher-public"};
            Require(LoadLocalCoins(stage, resources, old, reason) && old.database.ledger.Text() == idBefore &&
                old.database.localPort == port, VerifyError);
        }
        if (Scalar(ledger, "SELECT to_regprocedure('goldcraft_inventory.scenario_ledger()') IS NULL") == "t")
        {
            Require(Scalar(ledger, "SELECT to_regprocedure('goldcraft_inventory.scenario_apply("
                "uuid,uuid,bigint,smallint,text,bigint,uuid)') IS NULL") == "t", UnknownDebit);
            Run(ledger, CoinSchema);
        }
        if (Scalar(ledger, MissingFields) == "t") Run(ledger, CoinFields);
        if (!DebitReady(ledger)) Run(ledger, CoinDebit);
        Require(DebitReady(ledger), VerifyError);
        Require(Scalar(ledger, "SELECT goldcraft_inventory.scenario_ledger()") == idBefore, VerifyError);
        PreviewFields(ledger, idBefore);
        Run(ledger, "COMMIT");
        std::puts("Coin debit and refund enabled. Ledger ID, balances, inventory and history retained.");
    }
    const auto ledgerId = Scalar(ledger, "SELECT ledger FROM goldcraft_inventory.schema_version WHERE singleton AND version=1");
    Require(EventId::Parse(ledgerId).has_value(), "The database has no valid ledger identity.");
    if (upgrading)
    {
        Check(root, dest);
        if (remember && !cached) local.Remember(admin);
        return;
    }
    const auto config = "{\"enabled\":true,\"service\":\"bingsang_coins\",\"hostAddress\":\"127.0.0.1\","
        "\"ledger\":\"" + ledgerId + "\",\"outboxDirectory\":\"outbox\",\"itemBindings\":[]}\n";
    if (!Exists(cfg)) SaveNew(cfg, config);
    Require(Load(cfg) == config, "The original ledger identity must be preserved.");
    Check(root, stage);
    Require(MoveFileExW(stage.c_str(), dest.c_str(), MOVEFILE_WRITE_THROUGH) != 0,
        "Setup validated but private folder activation failed. Retain it and rerun the installer.");
    Check(root, dest);
    if (remember && !cached) local.Remember(admin);
    std::puts("Permanent coins and all four scenario items enabled for authenticated Steam accounts on next server start.");
}
}

int wmain(int argc, wchar_t** argv)
{
    using namespace coins;
    try
    {
        Require(argc >= 3, "Use CoinSetup.exe --check SERVER_FOLDER, or Install-Coins.cmd for first setup.");
        const fs::path root(argv[2]);
        ValidateRoot(root);
        Require(!std::getenv("PGPASSWORD") && !std::getenv("PGSERVICE") &&
            !std::getenv("GOLDCRAFT_CSO_PERSISTENCE_ROOT"),
            "A conflicting database environment was found. Preserve any existing ledger and check the server account.");
        const std::wstring_view mode(argv[1]);
        if (mode == L"--check" && argc == 3)
        {
            // Distinguish a positively identified older ledger from a failed
            // login, a changed ledger or an unexpected privilege grant.
            if (!Check(root, root / csol::persistence::CoinDirectory, true))
            {
                std::fputs("Existing ledger needs a one-time coin payment upgrade. "
                    "Keep the original database and .bingsang-coins folder.\n", stderr);
                return 2;
            }
        }
        else
        {
            Require((mode == L"--init" || mode == L"--upgrade") && (argc == 5 || argc == 6), "Invalid setup arguments.");
            const auto port = fs::path(argv[3]).string(), user = fs::path(argv[4]).string();
            Require(!port.empty() && port.size() <= 5 && port[0] != '0' && port.find_first_not_of("0123456789") == port.npos &&
                std::stoi(port) <= 65535, "Invalid local port.");
            Require(!user.empty() && user.size() <= 63 && user.find_first_not_of(
                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == user.npos, "Invalid administrator name.");
            const std::wstring_view option = argc == 6 ? argv[5] : L"";
            const bool passfile = option == L"--admin-passfile";
            const bool remember = option == L"--remember-admin";
            Require(argc == 5 || passfile || remember, "Invalid setup option.");
            Setup(root, port, user, passfile, remember, mode == L"--upgrade");
        }
        return 0;
    }
    catch (const std::runtime_error& e) { std::fprintf(stderr, "Coin setup stopped. %s\n", e.what()); }
    catch (...) { std::fputs("Coin setup stopped. Check the server folder and PostgreSQL.\n", stderr); }
    return 1;
}

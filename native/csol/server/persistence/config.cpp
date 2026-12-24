// SPDX-License-Identifier: GPL-3.0-or-later
#include "config.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <rapidjson/document.h>
#include <algorithm>
#include <set>

namespace csol::persistence {
namespace {
bool Text(const rapidjson::Value& value, std::string& text)
{
    if (!value.IsString() || value.GetStringLength() > 256) return false;
    text.assign(value.GetString(), value.GetStringLength());
    return std::none_of(text.begin(), text.end(), [](unsigned char c) { return c < 32 || c == 127; });
}
bool Fields(const rapidjson::Value& object, std::initializer_list<std::string_view> allowed)
{
    if (!object.IsObject()) return false;
    std::set<std::string_view> seen;
    for (auto member = object.MemberBegin(); member != object.MemberEnd(); ++member)
    {
        const std::string_view name(member->name.GetString(), member->name.GetStringLength());
        if (std::find(allowed.begin(), allowed.end(), name) == allowed.end() || !seen.insert(name).second)
            return false;
    }
    return true;
}
bool Timeout(const rapidjson::Value& root, const char* key, std::chrono::milliseconds& value)
{
    if (!root.HasMember(key)) return true;
    if (!root[key].IsUint() || root[key].GetUint() < 100 || root[key].GetUint() > 60000) return false;
    value = std::chrono::milliseconds(root[key].GetUint());
    return true;
}
bool OutboxPath(std::string_view text, const std::filesystem::path& root, std::filesystem::path& result)
{
    if (text.empty() || !root.is_absolute()) return false;
    // Only portable relative directory components. This also excludes ADS,
    // drive-relative paths, UNC paths and Windows trailing-dot aliases.
    std::size_t begin{};
    while (begin < text.size())
    {
        const auto slash = text.find('/', begin);
        const auto end = slash == text.npos ? text.size() : slash;
        const auto part = text.substr(begin, end - begin);
        if (part.empty() || part == "." || part == ".." || part.back() == '.' || part.back() == ' ' ||
            part.find_first_of("\\:<>\"|?*") != part.npos) return false;
        if (end == text.size()) break;
        begin = end + 1;
        if (begin == text.size()) return false;
    }
    const auto relative = std::filesystem::u8path(text.begin(), text.end());
    if (relative.has_root_path()) return false;
    result = root.lexically_normal() / relative;
    return true; // Journal::Open rejects actual reparse points before any write.
}
}

bool ReadConfiguration(std::string_view json, const std::filesystem::path& privateRoot,
    Configuration& configuration, std::string& error)
{
    const auto fail = [&](const char* message) { error = message; return false; };
    if (json.empty() || json.size() > 64 * 1024) return fail("Invalid persistence configuration size");
    if (json.find('\0') != json.npos) return fail("Invalid persistence configuration encoding");
    rapidjson::Document root;
    root.Parse<rapidjson::kParseValidateEncodingFlag>(json.data(), json.size());
    if (root.HasParseError() || !Fields(root, {"enabled", "service", "hostAddress", "ledger",
        "outboxDirectory", "connectTimeoutMilliseconds", "queryTimeoutMilliseconds", "itemBindings"}))
        return fail("Invalid or duplicate persistence configuration field");
    if (!root.HasMember("enabled") || !root["enabled"].IsBool()) return fail("Persistence enabled must be boolean");
    Configuration next;
    next.enabled = root["enabled"].GetBool();
    if (!next.enabled) { configuration = std::move(next); error.clear(); return true; }
    if (!root.HasMember("service") || !Text(root["service"], next.database.service) || !ValidAsset(next.database.service))
        return fail("Invalid PostgreSQL service name");
    if (!root.HasMember("hostAddress") || !Text(root["hostAddress"], next.database.hostAddress))
        return fail("Missing numeric PostgreSQL address");
    IN6_ADDR address{};
    if (InetPtonA(AF_INET, next.database.hostAddress.c_str(), &address) != 1 &&
        InetPtonA(AF_INET6, next.database.hostAddress.c_str(), &address) != 1)
        return fail("PostgreSQL address must be numeric");
    std::string ledger, outbox;
    if (!root.HasMember("ledger") || !Text(root["ledger"], ledger)) return fail("Missing persistence ledger UUID");
    const auto id = EventId::Parse(ledger);
    if (!id) return fail("Invalid persistence ledger UUID");
    next.database.ledger = *id;
    if (!root.HasMember("outboxDirectory") || !Text(root["outboxDirectory"], outbox) ||
        !OutboxPath(outbox, privateRoot, next.outbox)) return fail("Invalid private outbox directory");
    if (!Timeout(root, "connectTimeoutMilliseconds", next.database.connectTimeout) ||
        !Timeout(root, "queryTimeoutMilliseconds", next.database.queryTimeout))
        return fail("Persistence timeouts must be between 100 and 60000 milliseconds");
    if (!root.HasMember("itemBindings") || !root["itemBindings"].IsArray() || root["itemBindings"].Size() > 128)
        return fail("Invalid persistence item bindings");
    std::set<std::string> assets;
    for (const auto& binding : root["itemBindings"].GetArray())
    {
        std::string asset;
        if (!Fields(binding, {"itemId", "asset"}) || !binding.HasMember("itemId") ||
            !binding["itemId"].IsInt() || binding["itemId"].GetInt() <= 0 || !binding.HasMember("asset") ||
            !Text(binding["asset"], asset) || !ValidAsset(asset) || !assets.insert(asset).second ||
            !next.itemBindings.emplace(binding["itemId"].GetInt(), asset).second)
            return fail("Invalid or duplicate persistence item binding");
    }
    configuration = std::move(next);
    error.clear();
    return true;
}
}

// SPDX-License-Identifier: GPL-3.0-or-later
#include "ammo_enchant_config.hpp"
#include "settings_writer.hpp"

#include <rapidjson/document.h>
#include <rapidjson/memorystream.h>
#include <rapidjson/prettywriter.h>
#include <rapidjson/reader.h>
#include <rapidjson/stringbuffer.h>
#include <charconv>
#include <cmath>
#include <limits>
#include <memory>
#include <thread>

namespace csol::scenario::enchant
{
namespace
{
constexpr unsigned JsonFlags = rapidjson::kParseValidateEncodingFlag | rapidjson::kParseCommentsFlag |
    rapidjson::kParseFullPrecisionFlag | rapidjson::kParseIterativeFlag;
constexpr int Version = 1;
constexpr int MaxPrice = 1000000;
constexpr const char* ClassKeys[]{"sniper", "pistol", "rifle", "smg", "mg", "shotgun"};
static_assert(std::size(ClassKeys) == std::tuple_size_v<decltype(Config::classes)>);

std::string_view WithoutBom(std::string_view input)
{
    if (input.starts_with("\xEF\xBB\xBF")) input.remove_prefix(3);
    return input;
}

// Enumerate each key once, for both compact overrides and full templates.
// A masked weapon override keeps inheriting every omitted class setting.
template<class Archive, class Rule>
void WeaponFields(Archive& archive, Rule& rule, unsigned mask = ~0u)
{
    if (mask & WeaponOverride::Proc) archive.Real("proc_mult", rule.procMult, 0, 10);
    if (mask & WeaponOverride::Power) archive.Real("power_mult", rule.powerMult, 0, 10);
    if (mask & WeaponOverride::PerShot) archive.Flag("per_shot_only", rule.perShotOnly);
    if (mask & WeaponOverride::Pact) archive.Integer("pact_shots", rule.pactShots, 1, 1000);
}

template<class Archive, class Snapshot>
bool Fields(Archive& root, Snapshot& config)
{
    bool legacyAcid=false;
    root.Format();
    root.Flag("enabled", config.enabled);
    root.Flag("glint", config.glint);
    root.Flag("inherit", config.inherit);
    root.Group("economy", [&](auto& io) {
        io.Triple("pack_prices", config.prices, MaxPrice);
        io.Integer("reroll_price", config.reroll, 1, MaxPrice);
        io.Triple("xp_thresholds", config.xp, 65535);
        io.Triple("upgrade_prices", config.upgrade, MaxPrice);
        io.Real("xp_discount", config.discount, 0, .75f);
        io.Real("core_seconds", config.coreSeconds, 1, 300);
    });
    root.Group("limits", [&](auto& io) {
        io.Real("vulnerability", config.vulnerabilityCap, 1, 4);
        io.Real("jackpot_damage", config.jackpotCap, 1, 100000);
        io.Integer("cores", config.coreLimit, 1, 6);
        io.Integer("singularities", config.gravityLimit, 1, 8);
        io.Integer("pools", config.poolLimit, 1, 16);
        io.Integer("events_per_player_second", config.perSecond, 0, 8);
        io.Integer("events_per_frame", config.perFrame, 0, 16);
        io.Integer("lights", config.lights, 0, 4);
    });
    root.Group("damage", [&](auto& io) {
        auto& p = config.effects.power;
        io.Real("lv1", p.first, .01f, 4);
        io.Real("lv2", p.second, .01f, 4);
        io.Real("lv3", p.third, .01f, 4);
        io.Real("max", p.awakened, .01f, 4);
        io.Real("impact", p.impact, .01f, 1);
        io.Real("support", p.support, .01f, 1);
        io.Real("focused", p.focused, .01f, 1);
        io.Real("elite", p.elite, .001f, 1);
        io.Real("special", p.special, .001f, 1);
        io.Real("boss", p.boss, .0001f, 1);
        io.Real("wall", p.wall, .0001f, .1f);
    });
    root.Group("classes", [&](auto& classes) {
        for (std::size_t i = 0; i < config.classes.size(); ++i)
            classes.Group(ClassKeys[i], [&](auto& io) { WeaponFields(io, config.classes[i]); });
    });
    root.Group("weapons", [&](auto& table) { table.Overrides(config.weapons); });
    root.Group("enchants", [&](auto& table) {
        for (int id = 1; id <= Count; ++id)
        {
            auto& entry = config.entries[id];
            table.Group(Key(id), [&](auto& io) {
                io.Flag("enabled", entry.enabled);
                io.Integer("pack", entry.pack, 1, 3);
                io.Group("style", [&](auto& style) {
                    style.Color("primary", entry.style.primary);
                    style.Color("secondary", entry.style.secondary);
                    style.Real("speed", entry.style.speed, .05f, 5);
                    style.Real("pulse", entry.style.pulse, 0, 32);
                });
                io.Group("parameters", [&](auto& parameters) {
                    fx::Visit(config.effects, id, [&](const fx::Field& field, auto& value) {
                        parameters.Real(field.key, value, field.minimum, field.maximum, field.integer);
                        return true;
                    });
                    if (id == int(fx::EffectId::Acid)) legacyAcid = parameters.LegacyAcid();
                });
            });
        }
    });
    return legacyAcid;
}

struct Input
{
    const rapidjson::Value& object;
    std::string& error;
    std::string path;
    unsigned consumed{};

    void Fail(const char* key, const char* reason) const
    {
        if (error.empty()) error = path + (key ? std::string(".") + key : "") + ": " + reason;
    }
    const rapidjson::Value* Find(const char* key)
    {
        if (!error.empty()) return nullptr;
        const auto it = object.FindMember(key);
        if (it == object.MemberEnd()) return nullptr;
        ++consumed;
        return &it->value;
    }
    void Finish() const
    {
        // Only the first occurrence of each schema key is consumed. This also
        // rejects duplicates written with a different JSON escape spelling.
        if (object.MemberCount() != consumed) Fail(nullptr, "unknown or duplicate field");
    }
    template<class F> void Group(const char* key, F visit)
    {
        const auto* value = Find(key);
        if (!value) return;
        if (!value->IsObject()) return Fail(key, "expected an object");
        Input child{*value, error, path + "." + key};
        visit(child);
        child.Finish();
    }
    // Retired fields are accepted only in this entry and remain subject
    // to their old bounds and the archive's duplicate/unknown-key checks.
    bool LegacyAcid()
    {
        const unsigned before = consumed;
        float ignored{};
        for (const char* key : {"lv1_exposure", "lv2_exposure", "lv3_exposure"})
            Real(key, ignored, 0, .5f);
        for (const char* key : {"lv1_armor_loss", "lv2_armor_loss", "lv3_armor_loss"})
            Real(key, ignored, 0, 1);
        return consumed == before + 6 && !object.HasMember("lv1_dot") && !object.HasMember("lv2_dot") &&
            !object.HasMember("lv3_dot") && !object.HasMember("lv1_burst") && !object.HasMember("lv2_burst") &&
            !object.HasMember("lv3_burst") && !object.HasMember("radius");
    }
    void Format()
    {
        const auto* version = Find("version");
        if (!version || !version->IsInt() || version->GetInt() != Version)
            Fail("version", "expected integer 1");
    }
    void Flag(const char* key, bool& output)
    {
        if (const auto* value = Find(key))
        {
            if (!value->IsBool()) return Fail(key, "expected a boolean");
            output = value->GetBool();
        }
    }
    void Integer(const char* key, int& output, int low, int high)
    {
        if (const auto* value = Find(key))
        {
            if (!value->IsInt() || value->GetInt() < low || value->GetInt() > high)
                return Fail(key, "integer out of range");
            output = value->GetInt();
        }
    }
    void Triple(const char* key, std::array<int, 3>& output, int high)
    {
        const auto* list = Find(key);
        if (!list) return;
        if (!list->IsArray() || list->Size() != output.size())
            return Fail(key, "expected three values");
        unsigned index{};
        for (const auto& value : list->GetArray())
        {
            if (!value.IsInt() || value.GetInt() < 1 || value.GetInt() > high)
                return Fail(key, "integer out of range");
            output[index++] = value.GetInt();
        }
    }
    void Real(const char* key, float& output, float low, float high, bool integer = false)
    {
        const auto* value = Find(key);
        if (!value) return;
        if (!value->IsNumber()) return Fail(key, "expected a number");
        const double input = value->GetDouble();
        if (!std::isfinite(input) || std::abs(input) > std::numeric_limits<float>::max() ||
            (integer && input != std::trunc(input))) return Fail(key, "invalid numeric value");
        // Bounds are authored as floats. Compare in the same domain so the
        // shortest decimal for e.g. 1.15f is accepted when reloading the file.
        const auto number = static_cast<float>(input);
        if (number < low || number > high || (number == 0 && input != 0))
            return Fail(key, "number out of range");
        output = number;
    }
    void Color(const char* key, std::uint32_t& output)
    {
        const auto* value = Find(key);
        if (!value) return;
        if (!value->IsString() || value->GetStringLength() != 7 || value->GetString()[0] != '#')
            return Fail(key, "expected #RRGGBB");
        const char* digits = value->GetString() + 1;
        const auto parsed = std::from_chars(digits, digits + 6, output, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != digits + 6 || !output)
            Fail(key, "expected nonblack RGB color");
    }
    void Overrides(std::array<WeaponOverride, WeaponIdLimit>& weapons)
    {
        for (const auto& member : object.GetObject())
        {
            const auto* key = member.name.GetString();
            const auto* end = key + member.name.GetStringLength();
            int id{};
            const auto parsed = std::from_chars(key, end, id);
            if (parsed.ec != std::errc{} || parsed.ptr != end || *key == '0' || !ValidWeaponId(id))
                return Fail(nullptr, "invalid weapon ID");
            if (weapons[id].mask || !member.value.IsObject())
                return Fail(key, "duplicate or invalid weapon override");
            auto& change = weapons[id];
            Input child{member.value, error, path + "." + key};
            WeaponFields(child, change.rule);
            child.Finish();
            if (!error.empty()) return;
            if (member.value.HasMember("proc_mult")) change.mask |= WeaponOverride::Proc;
            if (member.value.HasMember("power_mult")) change.mask |= WeaponOverride::Power;
            if (member.value.HasMember("per_shot_only")) change.mask |= WeaponOverride::PerShot;
            if (member.value.HasMember("pact_shots")) change.mask |= WeaponOverride::Pact;
            if (!change.mask) return Fail(key, "empty weapon override");
            ++consumed;
        }
    }
};

struct Output
{
    rapidjson::PrettyWriter<rapidjson::StringBuffer>& writer;

    template<class F> void Group(const char* key, F visit)
    {
        writer.Key(key);
        writer.StartObject();
        visit(*this);
        writer.EndObject();
    }
    bool LegacyAcid() const { return false; }
    void Format() { writer.Key("version"); writer.Int(Version); }
    void Flag(const char* key, bool value) { writer.Key(key); writer.Bool(value); }
    void Integer(const char* key, int value, int, int) { writer.Key(key); writer.Int(value); }
    void Triple(const char* key, const std::array<int, 3>& values, int)
    {
        writer.Key(key);
        writer.StartArray();
        for (int value : values) writer.Int(value);
        writer.EndArray();
    }
    void Real(const char* key, float value, float, float, bool = false)
    {
        char text[64];
        const auto encoded = std::to_chars(text, text + sizeof(text), value, std::chars_format::general);
        writer.Key(key);
        writer.RawValue(text, std::size_t(encoded.ptr - text), rapidjson::kNumberType);
    }
    void Color(const char* key, std::uint32_t value)
    {
        char hex[] = "#000000";
        for (int i = 6; i >= 1; --i, value >>= 4) hex[i] = "0123456789ABCDEF"[value & 15];
        writer.Key(key);
        writer.String(hex);
    }
    void Overrides(const std::array<WeaponOverride, WeaponIdLimit>& weapons)
    {
        for (int id = 1; id < WeaponIdLimit; ++id)
        {
            const auto& change = weapons[id];
            if (change.mask) Group(std::to_string(id).c_str(), [&](auto& io) {
                WeaponFields(io, change.rule, change.mask);
            });
        }
    }
};

// Build three immutable text fragments around the two top-level switches at
// startup. A menu edit preserves owner comments, indentation, naming escapes,
// omitted keys and numeric spelling. Nested "enabled" flags are never touched.
struct SwitchOffsets : rapidjson::BaseReaderHandler<rapidjson::UTF8<>, SwitchOffsets>
{
    explicit SwitchOffsets(rapidjson::MemoryStream& source) : stream(source) {}
    rapidjson::MemoryStream& stream;
    struct Span { std::size_t begin{}, end{}; };
    Span enabled, glint;
    Span* selected{};
    unsigned depth{};
    std::size_t opening{};

    bool StartObject()
    {
        if (!depth) opening = stream.Tell();
        ++depth;
        return true;
    }
    bool EndObject(rapidjson::SizeType) { --depth; return true; }
    bool StartArray() { ++depth; return true; }
    bool EndArray(rapidjson::SizeType) { --depth; return true; }
    bool Key(const char* key, rapidjson::SizeType length, bool)
    {
        if (depth == 1)
        {
            const std::string_view name{key, length};
            selected = name == "enabled" ? &enabled : name == "glint" ? &glint : nullptr;
        }
        return true;
    }
    bool Bool(bool value)
    {
        if (depth == 1 && selected)
        {
            selected->end = stream.Tell();
            selected->begin = selected->end - (value ? 4 : 5);
            selected = nullptr;
        }
        return true;
    }
};

struct SwitchText
{
    std::string prefix, middle, suffix;
    bool glintFirst{};

    bool Prepare(std::string_view bytes)
    {
        const auto input = WithoutBom(bytes);
        const auto bom = bytes.size() - input.size();
        rapidjson::MemoryStream stream(input.data(), input.size());
        rapidjson::Reader reader;
        SwitchOffsets offsets(stream);
        if (!reader.Parse<JsonFlags>(stream, offsets) || offsets.opening >= input.size() ||
            input[offsets.opening] != '{') return false;
        auto first = offsets.enabled;
        auto second = offsets.glint;
        glintFirst = second.begin < first.begin;
        if (glintFirst) std::swap(first, second);
        if (first.begin)
        {
            prefix = bytes.substr(0, bom + first.begin);
            middle = input.substr(first.end, second.begin - first.end);
        }
        else
        {
            // A valid root always contains version. Insert only missing flags.
            prefix = bytes.substr(0, bom + offsets.opening + 1);
            prefix += glintFirst ? "\"glint\":" : "\"enabled\":";
            if (second.begin)
            {
                middle = ",";
                middle += input.substr(offsets.opening + 1, second.begin - offsets.opening - 1);
            }
            else
            {
                middle = ",\"glint\":";
                suffix = ",";
                suffix += input.substr(offsets.opening + 1);
                return true;
            }
        }
        suffix = input.substr(second.end);
        return true;
    }
    std::string Render(bool enabled, bool glint) const
    {
        if (glintFirst) std::swap(enabled, glint);
        std::string output;
        output.reserve(prefix.size() + middle.size() + suffix.size() + 10);
        output += prefix;
        output += enabled ? "true" : "false";
        output += middle;
        output += glint ? "true" : "false";
        output += suffix;
        return output;
    }
};

struct Service
{
    Config current;
    SwitchText text;
    std::unique_ptr<custom::detail::SettingsWriter> writer;
    std::thread::id owner;
    std::uint64_t revision{}, pending{};
    bool nextEnabled{}, nextGlint{};
    Service() { current.enabled = current.glint = false; }
} service;
}

bool ParseConfig(std::string_view json, Config& output, std::string& error)
{
    error.clear();
    if (json.empty() || json.size() > custom::MaximumBytes || json.find('\0') != json.npos)
    {
        error = "ammo_enchant: invalid document size or NUL byte";
        return false;
    }
    const auto input = WithoutBom(json);
    rapidjson::Document document;
    document.Parse<JsonFlags>(input.data(), input.size());
    if (document.HasParseError() || !document.IsObject())
    {
        error = "ammo_enchant: expected UTF-8 JSON object at byte " + std::to_string(document.GetErrorOffset());
        return false;
    }
    Config candidate;
    Input root{document, error, "ammo_enchant"};
    const bool legacyAcid = Fields(root, candidate);
    root.Finish();
    if (!error.empty()) return false;
    // Old generated templates pin every value. Only replace the complete
    // old factory pair in memory. A sparse or edited pair stays explicit.
    auto& bomb = candidate.effects.bomb;
    if (legacyAcid && bomb.chance == fx::Levels{.14f, .18f, .22f} &&
        bomb.icd == fx::Levels{1.8f, 1.45f, 1.1f})
    {
        constexpr fx::Config::Bomb current{};
        bomb.chance = current.chance;
        bomb.icd = current.icd;
    }
    if (!fx::Valid(candidate.effects))
    {
        error = "ammo_enchant: incompatible damage tiers or effect parameters";
        return false;
    }
    output = candidate;
    return true;
}

std::string SerializeConfig(const Config& config)
{
    rapidjson::StringBuffer buffer;
    rapidjson::PrettyWriter<rapidjson::StringBuffer> writer(buffer);
    writer.SetIndent(' ', 2);
    writer.SetFormatOptions(rapidjson::kFormatSingleLineArray);
    Output root{writer};
    writer.StartObject();
    Fields(root, config);
    writer.EndObject();
    std::string json(buffer.GetString(), buffer.GetSize());
    json += '\n';
    return json;
}

bool OpenConfig(const std::filesystem::path& gameDirectory, std::string& error)
{
    error.clear();
    if (service.writer)
    {
        error = "ammo_enchant: already initialized";
        return false;
    }
    try
    {
        custom::StoreError failure;
        std::optional<std::string> loaded;
        auto writer = custom::detail::SettingsWriter::Open(gameDirectory,
            custom::detail::Document::AmmoEnchant, loaded, failure);
        if (!writer) { error = failure.message; return false; }
        Config initial;
        const bool create = !loaded;
        if (create) loaded = SerializeConfig(initial);
        if (!ParseConfig(*loaded, initial, error)) return false;
        SwitchText text;
        Config check;
        if (!text.Prepare(*loaded) || !ParseConfig(text.Render(false, false), check, error))
        {
            if (error.empty()) error = "ammo_enchant: cannot locate switch fields";
            return false;
        }
        // Both false literals give the largest possible edit. Also verify an
        // asymmetric edit so accidentally exchanged offsets fail at startup.
        const bool switchMismatch = check.enabled || check.glint ||
            !ParseConfig(text.Render(true, false), check, error) || !check.enabled || check.glint;
        check.enabled = initial.enabled;
        check.glint = initial.glint;
        if (switchMismatch || check != initial)
        {
            error = "ammo_enchant: switch edit would change other settings";
            return false;
        }
        if (create && !writer->Initialize(std::move(*loaded), failure))
        {
            error = failure.message;
            return false;
        }
        service.current = initial;
        service.text = std::move(text);
        service.owner = std::this_thread::get_id();
        service.revision = writer->Revision();
        service.writer = std::move(writer);
        return true;
    }
    catch (const std::exception& exception)
    {
        error = exception.what();
        return false;
    }
}

void CloseConfig()
{
    if (!service.writer || std::this_thread::get_id() != service.owner) return;
    service.writer.reset(); // Drain one authorized write before SDK shutdown.
    service = Service{};
}

const Config& Settings() noexcept { return service.current; }
std::uint64_t ConfigRevision() noexcept { return service.revision; }
bool ConfigBusy() noexcept { return service.pending != 0; }

bool SaveSwitches(std::uint64_t expectedRevision, bool enabled, bool glint)
{
    if (!service.writer || std::this_thread::get_id() != service.owner || service.pending ||
        expectedRevision != service.revision ||
        (enabled == service.current.enabled && glint == service.current.glint)) return false;
    custom::StoreError error;
    service.pending = service.writer->Submit(expectedRevision, service.text.Render(enabled, glint), error);
    if (!service.pending) return false;
    service.nextEnabled = enabled;
    service.nextGlint = glint;
    return true;
}

SaveResult PollConfig(std::string& error)
{
    if (!service.pending) return SaveResult::Idle;
    if (std::this_thread::get_id() != service.owner)
    {
        error = "ammo_enchant: polling requires the server thread";
        return SaveResult::Failed;
    }
    const auto receipt = service.writer->Poll();
    if (!receipt) return SaveResult::Idle;
    const auto expected = service.pending;
    service.pending = 0;
    if (!receipt->success || receipt->transaction != expected)
    {
        error = receipt->error.message.empty() ? "ammo_enchant: invalid save receipt" : receipt->error.message;
        return SaveResult::Failed;
    }
    service.current.enabled = service.nextEnabled;
    service.current.glint = service.nextGlint;
    service.revision = receipt->revision;
    error.clear();
    return SaveResult::Saved;
}
}

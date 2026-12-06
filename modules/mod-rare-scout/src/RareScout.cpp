/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "AllCreatureScript.h"
#include "Chat.h"
#include "Creature.h"
#include "Config.h"
#include "DatabaseEnv.h"
#include "Log.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "WorldPacket.h"
#include "WorldSession.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <iomanip>
#include <map>
#include <mutex>
#include <tuple>
#include <unordered_set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

namespace
{
constexpr char Envelope[] = "RSCOUT\t";
constexpr char CardsEnvelope[] = "RCARDS\t";
constexpr std::size_t MaxRowsPerRequest = 3000;
std::atomic<bool> Enabled{true};
using Clock = std::chrono::steady_clock;

struct RareSpawn
{
    uint64 Guid;
    uint32 Entry;
    uint32 Rank;
    float X;
    float Y;
    std::string Name;
};

std::map<uint32, std::vector<RareSpawn>> RareSpawnsByMap;
std::map<std::pair<uint32, uint64>, uint32> RareSpawnRanks;
std::unordered_set<uint32> RareEntries;

struct RareLiveState
{
    float X;
    float Y;
    bool Alive;
};

using LiveKey = std::tuple<uint32, uint32, uint64>;
std::map<LiveKey, RareLiveState> LiveRares;
std::mutex LiveRaresMutex;
std::map<std::pair<ObjectGuid, std::string>, Clock::time_point> LastRequest;

std::string BuildExtraEntryFilter(std::unordered_set<uint32> const& entries)
{
    if (entries.empty())
        return {};

    std::ostringstream filter;
    filter << " OR ct.entry IN (";
    bool first = true;
    for (uint32 entry : entries)
    {
        if (!first)
            filter << ',';
        filter << entry;
        first = false;
    }
    filter << ')';
    return filter.str();
}

void ParseExtraEntries(std::string const& value, std::unordered_set<uint32>& entries)
{
    std::istringstream input(value);
    std::string token;
    while (std::getline(input, token, ','))
    {
        try
        {
            std::size_t parsed = 0;
            unsigned long entry = std::stoul(token, &parsed);
            if (parsed == token.size() && entry > 0 && entry <= UINT32_MAX)
                entries.insert(uint32(entry));
        }
        catch (...) { }
    }
}

std::string EscapeField(std::string const& value)
{
    std::string out;
    out.reserve(value.size());
    constexpr char Hex[] = "0123456789ABCDEF";
    for (unsigned char ch : value)
    {
        if (ch == '%' || ch == ',' || ch == ';' || ch == '~')
        {
            out += '%';
            out += Hex[ch >> 4];
            out += Hex[ch & 15];
        }
        else
            out += char(ch);
    }
    return out;
}

std::string Number(float value)
{
    std::ostringstream out;
    out << std::setprecision(7) << value;
    return out.str();
}

void Send(Player* player, std::string const& envelope, std::string const& payload)
{
    WorldPacket packet;
    ChatHandler::BuildChatPacket(packet, CHAT_MSG_WHISPER, LANG_ADDON, player, player,
        envelope + payload);
    player->SendDirectMessage(&packet);
}

bool ParseRequest(std::string const& message, uint32& mapId, std::string& token, std::string& envelope)
{
    if (message.size() > 240)
        return false;

    if (message.compare(0, sizeof(Envelope) - 1, Envelope) == 0)
        envelope = Envelope;
    else if (message.compare(0, sizeof(CardsEnvelope) - 1, CardsEnvelope) == 0)
        envelope = CardsEnvelope;
    else
        return false;

    std::string const header = envelope + "REQ~1~";
    std::size_t const tokenStart = message.find('~', header.size());
    if (tokenStart == std::string::npos)
        return false;

    try
    {
        std::size_t parsed = 0;
        unsigned long value = std::stoul(message.substr(header.size(), tokenStart - header.size()), &parsed);
        if (parsed != tokenStart - header.size() || value > 65535)
            return false;
        mapId = uint32(value);
    }
    catch (...)
    {
        return false;
    }

    token = message.substr(tokenStart + 1);
    return !token.empty() && token.size() <= 12
        && token.find_first_not_of("0123456789") == std::string::npos;
}
std::string LocalizedCreatureName(Player* player, RareSpawn const& spawn, bool* localized = nullptr)
{
    if (localized)
        *localized = false;
    std::string name = spawn.Name;
    if (CreatureLocale const* locale = sObjectMgr->GetCreatureLocale(spawn.Entry))
    {
        std::size_t localeIndex = player->GetSession()->GetSessionDbLocaleIndex();
        if (localeIndex < locale->Name.size() && !locale->Name[localeIndex].empty())
        {
            name = locale->Name[localeIndex];
            if (localized)
                *localized = true;
        }
    }
    return name;
}

void SendCatalog(Player* player, uint32 mapId, std::string const& token, std::string const& envelope)
{
    std::vector<std::string> rows;
    auto found = RareSpawnsByMap.find(mapId);
    if (found != RareSpawnsByMap.end() && envelope == CardsEnvelope)
    {
        rows.reserve(std::min(found->second.size(), MaxRowsPerRequest));
        for (RareSpawn const& spawn : found->second)
        {
            if (rows.size() >= MaxRowsPerRequest)
                break;
            std::string row = std::to_string(spawn.Guid) + ',' + std::to_string(spawn.Entry) + ','
                + std::to_string(spawn.Rank) + ',' + Number(spawn.X) + ',' + Number(spawn.Y) + ','
                + EscapeField(LocalizedCreatureName(player, spawn));
            if (row.size() <= 175)
                rows.push_back(std::move(row));
        }
    }
    else if (found != RareSpawnsByMap.end() && player->GetMapId() == mapId)
    {
        std::lock_guard<std::mutex> guard(LiveRaresMutex);
        rows.reserve(std::min(found->second.size(), MaxRowsPerRequest));
        for (RareSpawn const& spawn : found->second)
        {
            if (rows.size() >= MaxRowsPerRequest)
                break;
            auto live = LiveRares.find(std::make_tuple(mapId, player->GetInstanceId(), spawn.Guid));
            if (live == LiveRares.end())
                continue;

            RareLiveState const& state = live->second;
            bool localized = false;
            std::string name = LocalizedCreatureName(player, spawn, &localized);
            std::string row = std::to_string(spawn.Guid) + ',' + std::to_string(spawn.Entry) + ','
                + std::to_string(spawn.Rank) + ',' + Number(state.X) + ',' + Number(state.Y) + ','
                + EscapeField(name) + ',' + (state.Alive ? "1" : "0") + ',' + (localized ? "1" : "0");
            if (row.size() <= 175)
                rows.push_back(std::move(row));
        }
    }

    std::vector<std::string> parts;
    std::string part;
    for (std::string const& row : rows)
    {
        if (!part.empty() && part.size() + row.size() + 1 > 175)
        {
            parts.push_back(std::move(part));
            part.clear();
        }
        if (!part.empty())
            part += ';';
        part += row;
    }
    if (!part.empty())
        parts.push_back(std::move(part));

    Send(player, envelope, "BEGIN~1~" + token + '~' + std::to_string(mapId) + '~'
        + std::to_string(parts.size()) + '~' + std::to_string(rows.size()));
    for (std::size_t i = 0; i < parts.size(); ++i)
        Send(player, envelope, "PART~1~" + token + '~' + std::to_string(i + 1) + '~' + parts[i]);
    Send(player, envelope, "END~1~" + token);
}
class RareScoutWorldScript final : public WorldScript
{
public:
    RareScoutWorldScript() : WorldScript("RareScoutWorldScript") { }

    void OnStartup() override
    {
        RareSpawnsByMap.clear();
        RareSpawnRanks.clear();
        RareEntries.clear();
        std::unordered_set<uint32> extraEntries;
        ParseExtraEntries(sConfigMgr->GetOption<std::string>("RareScout.ExtraCreatureEntries", "16379"), extraEntries);
        {
            std::lock_guard<std::mutex> guard(LiveRaresMutex);
            LiveRares.clear();
        }
        Enabled.store(sConfigMgr->GetOption<bool>("RareScout.Enabled", true));
        std::string query =
            "SELECT c.guid, c.id, c.map, c.position_x, c.position_y, "
            "CASE WHEN EXISTS (SELECT 1 FROM instance_encounters ie WHERE ie.creditType = 0 AND ie.creditEntry = c.id) THEN 5 "
            "WHEN ct.rank = 3 THEN 3 WHEN ct.rank = 2 THEN 2 ELSE 4 END AS cardRank, ct.name "
            "FROM creature c INNER JOIN creature_template ct ON ct.entry = c.id "
            "WHERE (ct.rank IN (2, 3, 4) OR EXISTS (SELECT 1 FROM instance_encounters ie WHERE ie.creditType = 0 AND ie.creditEntry = c.id)";
        query += BuildExtraEntryFilter(extraEntries);
        query += ") "
            "AND c.spawnMask <> 0 "
            "ORDER BY c.map, c.id, c.guid";
        QueryResult result = WorldDatabase.Query(query);
        if (!result)
        {
            LOG_ERROR("module", "[mod-rare-scout] World database query returned no rare or boss spawns.");
            return;
        }

        do
        {
            Field* fields = result->Fetch();
            uint32 mapId = fields[2].Get<uint16>();
            uint64 spawnGuid = fields[0].Get<uint64>();
            uint32 entry = fields[1].Get<uint32>();
            uint32 rank = fields[5].Get<uint8>();
            RareSpawnsByMap[mapId].push_back({spawnGuid, entry, rank,
                fields[3].Get<float>(), fields[4].Get<float>(), fields[6].Get<std::string>()});
            RareSpawnRanks[{mapId, spawnGuid}] = rank;
            RareEntries.insert(entry);
        } while (result->NextRow());

        std::size_t count = 0;
        for (auto const& [mapId, spawns] : RareSpawnsByMap)
            count += spawns.size();
        LOG_INFO("module", "[mod-rare-scout] Loaded {} rare and boss spawn positions across {} maps.",
            count, RareSpawnsByMap.size());
    }
};

class RareScoutCreatureScript final : public AllCreatureScript
{
public:
    RareScoutCreatureScript() : AllCreatureScript("RareScoutCreatureScript") { }

    void OnCreatureAddWorld(Creature* creature) override { Update(creature); }
    void OnAllCreatureUpdate(Creature* creature, uint32 /*diff*/) override { Update(creature); }

    void OnCreatureRemoveWorld(Creature* creature) override
    {
        if (!creature || !creature->GetSpawnId())
            return;
        if (!RareEntries.contains(creature->GetEntry()))
            return;
        auto const spawnKey = std::make_pair(creature->GetMapId(), uint64(creature->GetSpawnId()));
        if (!RareSpawnRanks.contains(spawnKey))
            return;

        LiveKey const key{creature->GetMapId(), creature->GetInstanceId(), creature->GetSpawnId()};
        std::lock_guard<std::mutex> guard(LiveRaresMutex);
        if (!creature->IsAlive())
            LiveRares[key] = {creature->GetPositionX(), creature->GetPositionY(), false};
        else
        {
            auto found = LiveRares.find(key);
            if (found != LiveRares.end() && found->second.Alive)
                LiveRares.erase(found);
        }
    }

private:
    static void Update(Creature* creature)
    {
        if (!creature || !creature->GetSpawnId())
            return;
        if (!RareEntries.contains(creature->GetEntry()))
            return;
        auto const spawnKey = std::make_pair(creature->GetMapId(), uint64(creature->GetSpawnId()));
        auto rank = RareSpawnRanks.find(spawnKey);
        if (rank == RareSpawnRanks.end())
            return;

        LiveKey const key{creature->GetMapId(), creature->GetInstanceId(), creature->GetSpawnId()};
        RareLiveState const state{creature->GetPositionX(), creature->GetPositionY(), creature->IsAlive()};
        std::lock_guard<std::mutex> guard(LiveRaresMutex);
        LiveRares[key] = state;
    }
};
class RareScoutPlayerScript final : public PlayerScript
{
public:
    RareScoutPlayerScript() : PlayerScript("RareScoutPlayerScript",
        {PLAYERHOOK_CAN_PLAYER_USE_PRIVATE_CHAT, PLAYERHOOK_ON_LOGOUT}) { }

    bool OnPlayerCanUseChat(Player* player, uint32 type, uint32 language, std::string& message,
        Player* receiver) override
    {
        if (!Enabled.load() || language != LANG_ADDON)
            return true;

        std::string envelope;
        uint32 mapId = 0;
        std::string token;
        if (!ParseRequest(message, mapId, token, envelope))
            return true;
        if (!player || receiver != player || type != CHAT_MSG_WHISPER)
            return false;
        auto const now = Clock::now();
        auto requestKey = std::make_pair(player->GetGUID(), envelope);
        auto previous = LastRequest.find(requestKey);
        if (previous != LastRequest.end() && now - previous->second < std::chrono::seconds(1))
            return false;
        LastRequest[requestKey] = now;
        SendCatalog(player, mapId, token, envelope);
        return false;
    }

    void OnPlayerLogout(Player* player) override
    {
        LastRequest.erase(std::make_pair(player->GetGUID(), std::string(Envelope)));
        LastRequest.erase(std::make_pair(player->GetGUID(), std::string(CardsEnvelope)));
    }
};
}

void AddSC_rare_scout()
{
    new RareScoutWorldScript();
    new RareScoutPlayerScript();
    new RareScoutCreatureScript();
}










/*
 * This file is part of the AzerothCore Project. See AUTHORS file for Copyright information
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program. If not, see <http://www.gnu.org/licenses/>.
 */

#include "AllCreatureScript.h"
#include "CellImpl.h"
#include "Chat.h"
#include "Config.h"
#include "Creature.h"
#include "CreatureData.h"
#include "DBCStores.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "Group.h"
#include "ItemTemplate.h"
#include "LootMgr.h"
#include "Log.h"
#include "MapMgr.h"
#include "MiscScript.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "PlayerScript.h"
#include "Random.h"
#include "SpellInfo.h"
#include "TemporarySummon.h"
#include "UnitScript.h"
#include "WorldPacket.h"
#include "WorldScript.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <list>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
struct DiabloElitesConfig
{
    bool Enabled = false;
    uint32 MinPoolSize = 10;
    uint32 RatioDenominator = 20;
    float SizeMultiplier = 2.0f;
    float ExperienceMultiplier = 10.0f;
    float GoldMultiplier = 10.0f;
    float BonusQualityLootPct = 100.0f;
    bool AffixesEnabled = true;
    uint32 AffixesPerElite = 1;
    float FortifiedHealthPct = 400.0f;
    float FortifiedDamagePct = 200.0f;
    float TyrannicalHealthPct = 400.0f;
    float TyrannicalDamagePct = 200.0f;
    float MultipleEnemiesChance = 100.0f;
    float EnrageChance = 6.5f;
    uint32 EnrageIntervalMs = 2000;
    float RootsChance = 15.33f;
    uint32 RootsIntervalMs = 10000;
    float SanguineEffectPct = 6.0f;
    uint32 SanguineDurationMs = 12000;
    float SanguineRadius = 4.0f;
    float BurstingDamagePct = 2.5f;
    uint32 BurstingDurationMs = 5000;
    uint32 BurstingMaxStacks = 6;
    float BurstingRadius = 40.0f;
    float BolsteringHealthPct = 20.0f;
    float BolsteringDamagePct = 20.0f;
    float BolsteringRadius = 20.0f;
};

using SpawnEntry = std::pair<ObjectGuid::LowType, uint32>;
using SpawnPoolKey = std::tuple<uint16, uint32, uint32>;

constexpr std::string_view AddonQueryPrefix = "DEUI\tQUERY~1~";
constexpr std::string_view AddonPlateScanPrefix = "DEUI\tSCAN~1~";
constexpr float AddonPlateScanRange = 80.0f;
constexpr std::size_t AddonPlatePayloadLimit = 180;
constexpr uint32 EliteCloneCount = 3;
constexpr float EliteCloneScale = 1.5f;
constexpr uint32 BolsteringIdleResetMs = 30000;
constexpr uint32 BolsteringAuraSpellId = 55285;
constexpr char const* CloneMarkerKey = "DiabloElitesClone";
constexpr char const* EliteStateKey = "DiabloElitesState";

// Adapted from Old-Man-Warcraft/mod-mythic-enhanced by silviu20092; see the module README for the MIT notice.
enum class EliteAffix : uint8
{
    MultipleEnemies,
    Enrage,
    EntanglingRoots,
    Sanguine,
    Bursting,
    Bolstering,
    Tyrannical
};

enum class CreatureStatAffix : uint8
{
    None,
    Fortified,
    Tyrannical
};

struct CreatureAffixTimers
{
    uint32 Enrage = 0;
    uint32 Roots = 0;
};

struct SanguinePool
{
    uint32 MapId = 0;
    uint32 InstanceId = 0;
    float X = 0.0f;
    float Y = 0.0f;
    std::chrono::steady_clock::time_point ExpiresAt;
};

struct BurstingPlayerState
{
    uint8 Stacks = 0;
    uint32 TickTimer = 0;
    uint32 MapId = 0;
    uint32 InstanceId = 0;
    std::chrono::steady_clock::time_point ExpiresAt;
};

struct BolsteringCreatureState
{
    uint32 BaseHealth = 0;
    uint32 Stacks = 0;
    uint32 IdleMs = 0;
};

// Attached to the Creature object itself, so it disappears with it.
struct EliteCreatureState : public DataMap::Base
{
    bool CloneCheckPending = true;
};

// Keyed by spawn so that surviving clones are still counted when the elite is removed and re-created.
using CloneKey = std::tuple<uint32, uint32, ObjectGuid::LowType>;

DiabloElitesConfig Config;
std::set<SpawnEntry> EliteSpawnEntries;
std::map<CloneKey, std::vector<ObjectGuid>> EliteCloneGuids;
std::map<SpawnEntry, std::vector<EliteAffix>> EliteAffixes;
std::mutex RuntimeStateMutex;
std::map<uint64, CreatureAffixTimers> CreatureAffixTimerStates;
std::map<uint64, std::chrono::steady_clock::time_point> AddonPlateScanTimes;
std::vector<SanguinePool> SanguinePools;
std::map<uint64, uint32> SanguineTickTimers;
std::map<uint64, BurstingPlayerState> BurstingPlayerStates;
std::map<uint64, BolsteringCreatureState> BolsteringCreatureStates;
std::atomic_bool HasActiveSanguinePools = false;
std::atomic_bool HasActiveBurstingPlayers = false;
std::atomic_bool HasActiveBolstering = false;

template <typename T>
T ReadBoundedOption(char const* name, T defaultValue, T minimum, T maximum)
{
    T value = sConfigMgr->GetOption<T>(name, defaultValue);
    if (value >= minimum && value <= maximum)
        return value;

    LOG_ERROR("module", "[mod-diablo-elites] Config {}={} is outside [{}, {}]; using {}.",
        name, value, minimum, maximum, defaultValue);
    return defaultValue;
}

void LoadConfig()
{
    Config.Enabled = sConfigMgr->GetOption<bool>("DiabloElites.Enable", false);
    Config.MinPoolSize = ReadBoundedOption<uint32>("DiabloElites.MinPoolSize", 10, 2, 100000);
    Config.RatioDenominator = ReadBoundedOption<uint32>("DiabloElites.RatioDenominator", 20, 1, 10000);
    Config.SizeMultiplier = ReadBoundedOption<float>("DiabloElites.SizeMultiplier", 2.0f, 1.0f, 5.0f);
    Config.ExperienceMultiplier = ReadBoundedOption<float>("DiabloElites.ExperienceMultiplier", 10.0f, 1.0f, 100.0f);
    Config.GoldMultiplier = ReadBoundedOption<float>("DiabloElites.GoldMultiplier", 10.0f, 1.0f, 100.0f);
    Config.BonusQualityLootPct = ReadBoundedOption<float>("DiabloElites.BonusQualityLootPct", 100.0f, 0.0f, 5000.0f);
    Config.AffixesEnabled = sConfigMgr->GetOption<bool>("DiabloElites.Affixes.Enable", true);
    Config.AffixesPerElite = ReadBoundedOption<uint32>("DiabloElites.Affixes.PerElite", 1, 1, 7);
    Config.FortifiedHealthPct = ReadBoundedOption<float>(
        "DiabloElites.Affixes.FortifiedHealthPct", 400.0f, 0.0f, 1000.0f);
    Config.FortifiedDamagePct = ReadBoundedOption<float>(
        "DiabloElites.Affixes.FortifiedDamagePct", 200.0f, 0.0f, 1000.0f);
    Config.TyrannicalHealthPct = ReadBoundedOption<float>(
        "DiabloElites.Affixes.TyrannicalHealthPct", 400.0f, 0.0f, 1000.0f);
    Config.TyrannicalDamagePct = ReadBoundedOption<float>(
        "DiabloElites.Affixes.TyrannicalDamagePct", 200.0f, 0.0f, 1000.0f);
    Config.MultipleEnemiesChance = ReadBoundedOption<float>(
        "DiabloElites.Affixes.MultipleEnemiesChance", 100.0f, 0.0f, 100.0f);
    Config.EnrageChance = ReadBoundedOption<float>(
        "DiabloElites.Affixes.EnrageChance", 6.5f, 0.0f, 100.0f);
    Config.EnrageIntervalMs = ReadBoundedOption<uint32>(
        "DiabloElites.Affixes.EnrageIntervalMs", 2000, 1000, 60000);
    Config.RootsChance = ReadBoundedOption<float>(
        "DiabloElites.Affixes.RootsChance", 15.33f, 0.0f, 100.0f);
    Config.RootsIntervalMs = ReadBoundedOption<uint32>(
        "DiabloElites.Affixes.RootsIntervalMs", 10000, 1000, 60000);
    Config.SanguineEffectPct = ReadBoundedOption<float>(
        "DiabloElites.Affixes.SanguineEffectPct", 6.0f, 0.0f, 100.0f);
    Config.SanguineDurationMs = ReadBoundedOption<uint32>(
        "DiabloElites.Affixes.SanguineDurationMs", 12000, 1000, 120000);
    Config.SanguineRadius = ReadBoundedOption<float>(
        "DiabloElites.Affixes.SanguineRadius", 4.0f, 0.1f, 100.0f);
    Config.BurstingDamagePct = ReadBoundedOption<float>("DiabloElites.Affixes.BurstingDamagePct", 2.5f, 0.0f, 100.0f);
    Config.BurstingDurationMs = ReadBoundedOption<uint32>(
        "DiabloElites.Affixes.BurstingDurationMs", 5000, 1000, 120000);
    Config.BurstingMaxStacks = ReadBoundedOption<uint32>("DiabloElites.Affixes.BurstingMaxStacks", 6, 1, 10);
    Config.BurstingRadius = ReadBoundedOption<float>(
        "DiabloElites.Affixes.BurstingRadius", 40.0f, 1.0f, 200.0f);
    Config.BolsteringHealthPct = ReadBoundedOption<float>(
        "DiabloElites.Affixes.BolsteringHealthPct", 20.0f, 0.0f, 100.0f);
    Config.BolsteringDamagePct = ReadBoundedOption<float>(
        "DiabloElites.Affixes.BolsteringDamagePct", 20.0f, 0.0f, 100.0f);
    Config.BolsteringRadius = ReadBoundedOption<float>("DiabloElites.Affixes.BolsteringRadius", 20.0f, 1.0f, 100.0f);
}

bool IsElite(Creature const* creature)
{
    return Config.Enabled && creature && creature->GetSpawnId()
        && EliteSpawnEntries.contains({creature->GetSpawnId(), creature->GetEntry()});
}

bool IsBossTemplate(CreatureTemplate const* creatureTemplate)
{
    return creatureTemplate && (creatureTemplate->rank == CREATURE_ELITE_WORLDBOSS
        || (creatureTemplate->type_flags & CREATURE_TYPE_FLAG_BOSS_MOB));
}

bool IsBossCreature(Creature const* creature)
{
    if (!creature)
        return false;

    return creature->IsDungeonBoss() || creature->isWorldBoss()
        || IsBossTemplate(sObjectMgr->GetCreatureTemplate(creature->GetEntry()));
}

bool IsHostileToBothFactions(CreatureTemplate const* creatureTemplate)
{
    if (!creatureTemplate)
        return false;

    FactionTemplateEntry const* factionTemplate =
        sFactionTemplateStore.LookupEntry(creatureTemplate->faction);

    if (!factionTemplate)
        return false;

    // Generic PLAYER mask: hostile to both factions.
    bool const hostileToAlliance =
        factionTemplate->IsHostileToPlayers()
        || factionTemplate->IsHostileToAlliancePlayers();

    bool const hostileToHorde =
        factionTemplate->IsHostileToPlayers()
        || factionTemplate->IsHostileToHordePlayers();

    return hostileToAlliance && hostileToHorde;
}

CreatureStatAffix GetCreatureStatAffix(Creature const* creature)
{
    if (!Config.Enabled || !Config.AffixesEnabled || !IsElite(creature))
        return CreatureStatAffix::None;

    CreatureTemplate const* creatureTemplate = sObjectMgr->GetCreatureTemplate(creature->GetEntry());
    if (!creatureTemplate || creatureTemplate->npcflag
        || creatureTemplate->HasFlagsExtra(CREATURE_FLAG_EXTRA_TRIGGER)
        || creatureTemplate->type == CREATURE_TYPE_CRITTER)
        return CreatureStatAffix::None;

    if (creature->IsDungeonBoss() || creature->isWorldBoss()
        || creatureTemplate->rank == CREATURE_ELITE_WORLDBOSS)
        return CreatureStatAffix::Tyrannical;

    return CreatureStatAffix::Fortified;
}

bool HasAffix(Creature const* creature, EliteAffix affix)
{
    if (!Config.AffixesEnabled || !creature || IsBossCreature(creature))
        return false;

    if (!IsElite(creature))
        return false;

    auto itr = EliteAffixes.find({creature->GetSpawnId(), creature->GetEntry()});
    return itr != EliteAffixes.end()
        && std::find(itr->second.begin(), itr->second.end(), affix) != itr->second.end();
}

bool ParseAddonRequest(std::string const& message, std::string_view prefix, uint32& requestId)
{
    std::string_view const messageView(message);
    if (!messageView.starts_with(prefix))
        return false;

    std::string_view const requestView = messageView.substr(prefix.size());
    auto const result = std::from_chars(requestView.data(), requestView.data() + requestView.size(), requestId);
    return result.ec == std::errc{} && result.ptr == requestView.data() + requestView.size()
        && requestId > 0 && requestId <= 999999;
}

bool ParseAddonQuery(std::string const& message, uint32& requestId)
{
    return ParseAddonRequest(message, AddonQueryPrefix, requestId);
}

bool ParseAddonPlateScan(std::string const& message, uint32& requestId)
{
    return ParseAddonRequest(message, AddonPlateScanPrefix, requestId);
}

void AppendAddonAffixCode(std::string& codes, char code)
{
    if (!codes.empty())
        codes += ',';

    codes += code;
}

std::string GetAddonAffixCodes(Creature const* creature)
{
    std::string codes;
    CreatureStatAffix const statAffix = GetCreatureStatAffix(creature);
    if (statAffix == CreatureStatAffix::Fortified)
        AppendAddonAffixCode(codes, 'F');
    if (statAffix == CreatureStatAffix::Tyrannical || HasAffix(creature, EliteAffix::Tyrannical))
        AppendAddonAffixCode(codes, 'T');

    if (HasAffix(creature, EliteAffix::MultipleEnemies))
        AppendAddonAffixCode(codes, 'M');
    if (HasAffix(creature, EliteAffix::Enrage))
        AppendAddonAffixCode(codes, 'E');
    if (HasAffix(creature, EliteAffix::EntanglingRoots))
        AppendAddonAffixCode(codes, 'R');
    if (HasAffix(creature, EliteAffix::Sanguine))
        AppendAddonAffixCode(codes, 'S');
    if (HasAffix(creature, EliteAffix::Bursting))
        AppendAddonAffixCode(codes, 'B');
    if (HasAffix(creature, EliteAffix::Bolstering))
        AppendAddonAffixCode(codes, 'O');

    return codes;
}

uint32 MultiplyAndClamp(uint32 value, float multiplier)
{
    double scaled = std::ceil(static_cast<double>(value) * multiplier);
    return static_cast<uint32>(std::min(scaled, static_cast<double>(std::numeric_limits<uint32>::max())));
}

// Bosses get Tyrannical as their stat affix. Other elites get Fortified, and Tyrannical stacks on top
// of it (additively) when it was drawn as their random affix.
std::pair<float, float> GetStatBonusPct(Creature const* creature)
{
    float healthPct = 0.0f;
    float damagePct = 0.0f;
    CreatureStatAffix const statAffix = GetCreatureStatAffix(creature);
    if (statAffix == CreatureStatAffix::Fortified)
    {
        healthPct = Config.FortifiedHealthPct;
        damagePct = Config.FortifiedDamagePct;
    }

    if (statAffix == CreatureStatAffix::Tyrannical || HasAffix(creature, EliteAffix::Tyrannical))
    {
        healthPct += Config.TyrannicalHealthPct;
        damagePct += Config.TyrannicalDamagePct;
    }

    return {healthPct, damagePct};
}

void ApplyCreatureStatAffix(Creature* creature)
{
    if (!creature)
        return;

    float const healthPct = GetStatBonusPct(creature).first;
    if (healthPct <= 0.0f)
        return;

    uint32 const baseHealth = creature->GetCreateHealth();
    if (!baseHealth)
        return;

    float const healthMultiplier = 1.0f + healthPct / 100.0f;
    uint32 const modifiedHealth = MultiplyAndClamp(baseHealth, healthMultiplier);
    creature->SetCreateHealth(modifiedHealth);
    creature->SetStatFlatModifier(UNIT_MOD_HEALTH, BASE_VALUE, static_cast<float>(modifiedHealth));
    creature->UpdateAllStats();
    creature->SetFullHealth();
}

bool IsWithinRadius(Unit const* first, Unit const* second, float radius)
{
    float const dx = first->GetPositionX() - second->GetPositionX();
    float const dy = first->GetPositionY() - second->GetPositionY();
    return dx * dx + dy * dy <= radius * radius;
}

bool IsWithinRadius(Unit const* unit, float x, float y, float radius)
{
    float const dx = unit->GetPositionX() - x;
    float const dy = unit->GetPositionY() - y;
    return dx * dx + dy * dy <= radius * radius;
}

void BuildEliteAffixList()
{
    EliteAffixes.clear();
    if (!Config.AffixesEnabled)
        return;

    std::array<EliteAffix, 7> const affixPool =
    {
        EliteAffix::MultipleEnemies,
        EliteAffix::Enrage,
        EliteAffix::EntanglingRoots,
        EliteAffix::Sanguine,
        EliteAffix::Bursting,
        EliteAffix::Bolstering,
        EliteAffix::Tyrannical
    };

    for (SpawnEntry const& spawn : EliteSpawnEntries)
    {
        if (IsBossTemplate(sObjectMgr->GetCreatureTemplate(spawn.second)))
            continue;

        std::vector<EliteAffix> remainingAffixes(affixPool.begin(), affixPool.end());
        std::vector<EliteAffix> selectedAffixes;
        selectedAffixes.reserve(Config.AffixesPerElite);

        for (uint32 i = 0; i < Config.AffixesPerElite; ++i)
        {
            std::size_t const index = urand(0, static_cast<uint32>(remainingAffixes.size() - 1));
            selectedAffixes.push_back(remainingAffixes[index]);
            remainingAffixes.erase(remainingAffixes.begin() + static_cast<std::ptrdiff_t>(index));
        }

        EliteAffixes.emplace(spawn, std::move(selectedAffixes));
    }
}

void UpdateSanguineUnit(Unit* unit, uint32 diff)
{
    if (!unit || !unit->GetMap() || !HasActiveSanguinePools.load(std::memory_order_relaxed))
        return;

    Creature* creature = unit->ToCreature();
    if (creature && !IsElite(creature))
        return;

    bool shouldApplyEffect = false;
    uint64 const guid = unit->GetGUID().GetRawValue();
    uint32 const mapId = unit->GetMapId();
    uint32 const instanceId = unit->GetMap()->GetInstanceId();
    std::chrono::steady_clock::time_point const now = std::chrono::steady_clock::now();

    {
        std::lock_guard<std::mutex> lock(RuntimeStateMutex);
        std::erase_if(SanguinePools, [now](SanguinePool const& pool)
        {
            return now >= pool.ExpiresAt;
        });
        HasActiveSanguinePools.store(!SanguinePools.empty(), std::memory_order_relaxed);

        bool isInsidePool = std::any_of(SanguinePools.begin(), SanguinePools.end(),
            [unit, mapId, instanceId](SanguinePool const& pool)
            {
                return pool.MapId == mapId && pool.InstanceId == instanceId
                    && IsWithinRadius(unit, pool.X, pool.Y, Config.SanguineRadius);
            });

        if (isInsidePool)
        {
            uint64 const elapsed = uint64(SanguineTickTimers[guid]) + diff;
            shouldApplyEffect = elapsed >= 1000;
            SanguineTickTimers[guid] = static_cast<uint32>(elapsed % 1000);
        }
        else
            SanguineTickTimers.erase(guid);
    }

    if (!shouldApplyEffect || !unit->IsAlive())
        return;

    uint32 const amount = std::max<uint32>(1, MultiplyAndClamp(unit->GetMaxHealth(),
        Config.SanguineEffectPct / 100.0f));
    int32 const effectAmount = static_cast<int32>(std::min<uint32>(amount,
        static_cast<uint32>(std::numeric_limits<int32>::max())));

    if (Player* player = unit->ToPlayer())
    {
        if (Config.SanguineEffectPct > 0.0f)
            player->ModifyHealth(-effectAmount);

        return;
    }

    CreatureTemplate const* creatureTemplate = creature
        ? sObjectMgr->GetCreatureTemplate(creature->GetEntry())
        : nullptr;
    if (creature && creatureTemplate && creatureTemplate->rank == CREATURE_ELITE_NORMAL
        && !IsBossCreature(creature)
        && Config.SanguineEffectPct > 0.0f)
        creature->ModifyHealth(effectAmount);
}

void UpdatePlayerAffixes(Player* player, uint32 diff)
{
    if (!player || !Config.Enabled || !Config.AffixesEnabled)
        return;

    UpdateSanguineUnit(player, diff);
    if (!HasActiveBurstingPlayers.load(std::memory_order_relaxed))
        return;

    uint8 stacks = 0;
    uint32 damageTicks = 0;
    uint64 const guid = player->GetGUID().GetRawValue();
    uint32 const mapId = player->GetMapId();
    uint32 const instanceId = player->GetMap() ? player->GetMap()->GetInstanceId() : 0;
    std::chrono::steady_clock::time_point const now = std::chrono::steady_clock::now();

    {
        std::lock_guard<std::mutex> lock(RuntimeStateMutex);
        auto itr = BurstingPlayerStates.find(guid);
        if (itr != BurstingPlayerStates.end())
        {
            if (now >= itr->second.ExpiresAt || itr->second.MapId != mapId || itr->second.InstanceId != instanceId)
                BurstingPlayerStates.erase(itr);
            else
            {
                uint64 const elapsed = uint64(itr->second.TickTimer) + diff;
                damageTicks = static_cast<uint32>(std::min<uint64>(elapsed / 1000,
                    Config.BurstingDurationMs / 1000));
                itr->second.TickTimer = static_cast<uint32>(elapsed % 1000);
                stacks = itr->second.Stacks;
            }
        }

        HasActiveBurstingPlayers.store(!BurstingPlayerStates.empty(), std::memory_order_relaxed);
    }

    if (!player->IsAlive() || !stacks || !damageTicks || Config.BurstingDamagePct <= 0.0f)
        return;

    uint32 const damage = std::max<uint32>(1, MultiplyAndClamp(player->GetMaxHealth(),
        Config.BurstingDamagePct * stacks / 100.0f));
    int32 const damageAmount = static_cast<int32>(std::min<uint32>(damage,
        static_cast<uint32>(std::numeric_limits<int32>::max())));

    for (uint32 i = 0; i < damageTicks && player->IsAlive(); ++i)
        player->ModifyHealth(-damageAmount);
}

void UpdateEliteCombatAffixes(Creature* creature, uint32 diff)
{
    if (!creature->IsAlive() || !creature->IsInCombat())
        return;

    Unit* victim = creature->GetVictim();
    if (!victim || !victim->IsPlayer())
        return;

    bool const hasEnrage = HasAffix(creature, EliteAffix::Enrage);
    bool const hasRoots = HasAffix(creature, EliteAffix::EntanglingRoots);
    if (!hasEnrage && !hasRoots)
        return;

    bool checkEnrage = false;
    bool checkRoots = false;
    {
        std::lock_guard<std::mutex> lock(RuntimeStateMutex);
        CreatureAffixTimers& timers = CreatureAffixTimerStates[creature->GetGUID().GetRawValue()];

        if (hasEnrage)
        {
            uint64 const elapsed = uint64(timers.Enrage) + diff;
            checkEnrage = elapsed >= Config.EnrageIntervalMs;
            timers.Enrage = static_cast<uint32>(elapsed % Config.EnrageIntervalMs);
        }

        if (hasRoots)
        {
            uint64 const elapsed = uint64(timers.Roots) + diff;
            checkRoots = elapsed >= Config.RootsIntervalMs;
            timers.Roots = static_cast<uint32>(elapsed % Config.RootsIntervalMs);
        }
    }

    if (checkEnrage && Config.EnrageChance > 0.0f && roll_chance_f(Config.EnrageChance)
        && !creature->HasAura(55285))
        creature->CastSpell(creature, 55285, true);

    if (checkRoots && Config.RootsChance > 0.0f && roll_chance_f(Config.RootsChance)
        && !victim->HasAura(57095))
        creature->CastSpell(victim, 57095, true);
}

void ApplyBolstering(Creature* creature)
{
    if (!creature || creature->isDead())
        return;

    float const healthPct = creature->GetHealthPct();
    uint32 newMaxHealth = 0;
    {
        std::lock_guard<std::mutex> lock(RuntimeStateMutex);
        BolsteringCreatureState& state = BolsteringCreatureStates[creature->GetGUID().GetRawValue()];
        if (!state.BaseHealth)
            state.BaseHealth = creature->GetCreateHealth();

        if (!state.BaseHealth)
            return;

        ++state.Stacks;
        state.IdleMs = 0;
        float const multiplier = 1.0f + Config.BolsteringHealthPct * state.Stacks / 100.0f;
        newMaxHealth = MultiplyAndClamp(state.BaseHealth, multiplier);
        HasActiveBolstering.store(true, std::memory_order_relaxed);
    }

    creature->SetCreateHealth(newMaxHealth);
    creature->SetMaxHealth(newMaxHealth);
    creature->SetStatFlatModifier(UNIT_MOD_HEALTH, BASE_VALUE, static_cast<float>(newMaxHealth));
    creature->SetHealth(static_cast<uint32>(newMaxHealth * (healthPct / 100.0f)));
    creature->ResetPlayerDamageReq();
    creature->CastSpell(creature, BolsteringAuraSpellId, true);
}

void ResetBolstering(Creature* creature)
{
    if (!creature || !HasActiveBolstering.load(std::memory_order_relaxed))
        return;

    uint32 baseHealth = 0;
    {
        std::lock_guard<std::mutex> lock(RuntimeStateMutex);
        auto const itr = BolsteringCreatureStates.find(creature->GetGUID().GetRawValue());
        if (itr == BolsteringCreatureStates.end())
            return;

        baseHealth = itr->second.BaseHealth;
        BolsteringCreatureStates.erase(itr);
        HasActiveBolstering.store(!BolsteringCreatureStates.empty(), std::memory_order_relaxed);
    }

    if (!baseHealth || !creature->IsAlive())
        return;

    float const healthPct = creature->GetHealthPct();
    creature->RemoveAurasDueToSpell(BolsteringAuraSpellId);
    creature->SetCreateHealth(baseHealth);
    creature->SetMaxHealth(baseHealth);
    creature->SetStatFlatModifier(UNIT_MOD_HEALTH, BASE_VALUE, static_cast<float>(baseHealth));
    creature->SetHealth(static_cast<uint32>(baseHealth * (healthPct / 100.0f)));
    creature->ResetPlayerDamageReq();
}

// Catches the cases without an evade, such as a bolstered elite that was never pulled.
void UpdateBolsteringReset(Creature* creature, uint32 diff)
{
    if (!creature->IsAlive() || !HasActiveBolstering.load(std::memory_order_relaxed))
        return;

    {
        std::lock_guard<std::mutex> lock(RuntimeStateMutex);
        auto const itr = BolsteringCreatureStates.find(creature->GetGUID().GetRawValue());
        if (itr == BolsteringCreatureStates.end())
            return;

        if (creature->IsInCombat())
        {
            itr->second.IdleMs = 0;
            return;
        }

        itr->second.IdleMs += diff;
        if (itr->second.IdleMs < BolsteringIdleResetMs)
            return;
    }

    ResetBolstering(creature);
}

void HandleEliteDeath(Creature* creature)
{
    if (HasAffix(creature, EliteAffix::Sanguine) && creature->GetMap())
    {
        SanguinePool pool;
        pool.MapId = creature->GetMapId();
        pool.InstanceId = creature->GetMap()->GetInstanceId();
        pool.X = creature->GetPositionX();
        pool.Y = creature->GetPositionY();
        pool.ExpiresAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(Config.SanguineDurationMs);

        std::lock_guard<std::mutex> lock(RuntimeStateMutex);
        SanguinePools.push_back(pool);
        HasActiveSanguinePools.store(true, std::memory_order_relaxed);
    }

    if (HasAffix(creature, EliteAffix::Bursting) && creature->GetMap())
    {
        std::chrono::steady_clock::time_point const now = std::chrono::steady_clock::now();
        Map::PlayerList const& players = creature->GetMap()->GetPlayers();
        uint32 const mapId = creature->GetMapId();
        uint32 const instanceId = creature->GetMap()->GetInstanceId();
        std::lock_guard<std::mutex> lock(RuntimeStateMutex);
        for (Map::PlayerList::const_iterator itr = players.begin(); itr != players.end(); ++itr)
        {
            Player* player = itr->GetSource();
            if (!player || !player->IsAlive() || !IsWithinRadius(player, creature, Config.BurstingRadius))
                continue;

            BurstingPlayerState& state = BurstingPlayerStates[player->GetGUID().GetRawValue()];
            if (now >= state.ExpiresAt)
                state = {};

            state.Stacks = static_cast<uint8>(std::min<uint32>(Config.BurstingMaxStacks, state.Stacks + 1));
            state.MapId = mapId;
            state.InstanceId = instanceId;
            state.ExpiresAt = now + std::chrono::milliseconds(Config.BurstingDurationMs);
        }

        HasActiveBurstingPlayers.store(!BurstingPlayerStates.empty(), std::memory_order_relaxed);
    }

    if (!HasAffix(creature, EliteAffix::Bolstering) || !creature->GetMap())
        return;

    std::list<Unit*> nearbyUnits;
    Acore::AnyFriendlyUnitInObjectRangeCheck check(creature, creature, Config.BolsteringRadius);
    Acore::UnitListSearcher<Acore::AnyFriendlyUnitInObjectRangeCheck> searcher(creature, nearbyUnits, check);
    Cell::VisitObjects(creature, searcher, Config.BolsteringRadius);

    for (Unit* unit : nearbyUnits)
    {
        Creature* nearbyCreature = unit ? unit->ToCreature() : nullptr;
        if (!nearbyCreature || nearbyCreature == creature || nearbyCreature->isDead()
            || !IsElite(nearbyCreature) || IsBossCreature(nearbyCreature))
            continue;

        CreatureTemplate const* creatureTemplate = sObjectMgr->GetCreatureTemplate(nearbyCreature->GetEntry());
        if (!creatureTemplate || creatureTemplate->rank != CREATURE_ELITE_NORMAL)
            continue;

        ApplyBolstering(nearbyCreature);
    }
}

// Brings the pack back to EliteCloneCount clones, after a spawn, a respawn or an evade.
void UpdateEliteClones(Creature* creature)
{
    EliteCreatureState* state = creature->CustomData.GetDefault<EliteCreatureState>(EliteStateKey);
    if (!state->CloneCheckPending || !creature->IsAlive() || creature->IsInEvadeMode() || !creature->GetMap())
        return;

    state->CloneCheckPending = false;
    if (!HasAffix(creature, EliteAffix::MultipleEnemies))
        return;

    CloneKey const key{creature->GetMapId(), creature->GetMap()->GetInstanceId(), creature->GetSpawnId()};
    std::vector<ObjectGuid> clones;
    {
        std::lock_guard<std::mutex> lock(RuntimeStateMutex);
        clones = EliteCloneGuids[key];
    }

    std::erase_if(clones, [creature](ObjectGuid const& guid)
    {
        Creature* clone = ObjectAccessor::GetCreature(*creature, guid);
        return !clone || !clone->IsAlive();
    });

    // The chance only decides whether a new pack appears; a damaged pack is always refilled.
    if (clones.empty() && !roll_chance_f(Config.MultipleEnemiesChance))
        return;

    while (clones.size() < EliteCloneCount)
    {
        Position pos = creature->GetRandomNearPosition(6.0f);
        pos.SetOrientation(creature->GetOrientation());

        TempSummon* clone = creature->SummonCreature(creature->GetEntry(), pos, TEMPSUMMON_CORPSE_DESPAWN);
        if (!clone)
        {
            LOG_WARN("module", "[mod-diablo-elites] Could not summon an extra enemy for elite spawn {}.",
                creature->GetSpawnId());
            break;
        }

        clone->CustomData.GetDefault<DataMap::Base>(CloneMarkerKey);
        clone->SetLootRewardDisabled(true);
        float const nativeScale = clone->GetNativeObjectScale();
        if (nativeScale > 0.0f)
            clone->SetObjectScale(nativeScale * EliteCloneScale);

        clone->SetFullHealth();
        clones.push_back(clone->GetGUID());
    }

    std::lock_guard<std::mutex> lock(RuntimeStateMutex);
    EliteCloneGuids[key] = std::move(clones);
}

void SendAddonMessage(Player* player, std::string const& message)
{
    WorldPacket packet;
    ChatHandler::BuildChatPacket(packet, CHAT_MSG_WHISPER, LANG_ADDON, player, player, message);
    player->SendDirectMessage(&packet);
}

void SendAddonTargetState(Player* player, uint32 requestId)
{
    Unit* selectedUnit = player->GetSelectedUnit();
    Creature* creature = selectedUnit ? selectedUnit->ToCreature() : nullptr;
    bool const isElite = IsElite(creature);
    std::string affixCodes = isElite ? GetAddonAffixCodes(creature) : std::string{};

    std::string message = "DEUI\t";
    message += isElite ? "STATE~1~" : "NONE~1~";
    message += std::to_string(requestId);
    if (isElite)
    {
        message += '~';
        message += affixCodes;
    }

    SendAddonMessage(player, message);
}

struct DiabloElitePlateRangeCheck
{
    WorldObject const* Observer;

    bool operator()(Unit* unit) const
    {
        Creature* creature = unit ? unit->ToCreature() : nullptr;
        return creature && creature->IsAlive() && IsElite(creature)
            && Observer->IsWithinDist(creature, AddonPlateScanRange, false);
    }
};

bool AllowAddonPlateScan(Player* player)
{
    uint64 const guid = player->GetGUID().GetRawValue();
    auto const now = std::chrono::steady_clock::now();

    std::lock_guard<std::mutex> lock(RuntimeStateMutex);
    auto const itr = AddonPlateScanTimes.find(guid);
    if (itr != AddonPlateScanTimes.end() && now - itr->second < std::chrono::seconds(1))
        return false;

    AddonPlateScanTimes[guid] = now;
    return true;
}

void SendAddonPlateStates(Player* player, uint32 requestId)
{
    std::list<Creature*> elites;
    if (player->GetMap())
    {
        DiabloElitePlateRangeCheck check{ player };
        Acore::CreatureListSearcher<DiabloElitePlateRangeCheck> searcher(player, elites, check);
        Cell::VisitObjects(player, searcher, AddonPlateScanRange);
    }

    std::set<ObjectGuid::LowType> counters;
    for (Creature* creature : elites)
        counters.insert(creature->GetGUID().GetCounter());

    std::vector<std::string> chunks;
    std::string chunk;
    for (ObjectGuid::LowType counter : counters)
    {
        std::string const value = std::to_string(counter);
        if (!chunk.empty() && chunk.size() + value.size() + 1 > AddonPlatePayloadLimit)
        {
            chunks.push_back(chunk);
            chunk.clear();
        }

        if (!chunk.empty())
            chunk += ',';

        chunk += value;
    }
    chunks.push_back(chunk);

    for (std::size_t i = 0; i < chunks.size(); ++i)
    {
        std::string message = "DEUI\tPLATES~1~";
        message += std::to_string(requestId);
        message += i + 1 == chunks.size() ? "~1~" : "~0~";
        message += chunks[i];
        SendAddonMessage(player, message);
    }
}

void ClearCreatureAffixState(Creature* creature)
{
    if (!creature)
        return;

    std::lock_guard<std::mutex> lock(RuntimeStateMutex);
    uint64 const guid = creature->GetGUID().GetRawValue();
    CreatureAffixTimerStates.erase(guid);
    SanguineTickTimers.erase(guid);
    BolsteringCreatureStates.erase(guid);
    HasActiveBolstering.store(!BolsteringCreatureStates.empty(), std::memory_order_relaxed);
}

void BuildEliteSpawnList()
{
    EliteSpawnEntries.clear();
    EliteAffixes.clear();
    std::map<SpawnPoolKey, std::vector<SpawnEntry>> spawnPools;

    for (auto const& [spawnId, data] : sObjectMgr->GetAllCreatureData())
    {
        if (!spawnId || !data.spawnMask || !MapMgr::IsValidMapCoord(data.mapid, data.posX, data.posY, data.posZ))
            continue;

        uint32 phaseMask = data.phaseMask ? data.phaseMask : PHASEMASK_NORMAL;
        uint32 zoneId = sMapMgr->GetZoneId(phaseMask, data.mapid, data.posX, data.posY, data.posZ);
        if (!zoneId)
            continue;

        std::array<uint32, 3> entries{data.id, data.id2, data.id3};
        std::set<uint32> seenEntries;
        for (uint32 entry : entries)
        {
            if (!entry || !seenEntries.insert(entry).second)
                continue;

            CreatureTemplate const* creatureTemplate =
                sObjectMgr->GetCreatureTemplate(entry);

            if (!creatureTemplate
                || creatureTemplate->rank != CREATURE_ELITE_NORMAL
                || creatureTemplate->npcflag
                || creatureTemplate->HasFlagsExtra(CREATURE_FLAG_EXTRA_TRIGGER)
                || !IsHostileToBothFactions(creatureTemplate))
                continue;

            spawnPools[{data.mapid, zoneId, entry}].emplace_back(spawnId, entry);
        }
    }

    std::size_t eligibleSpawns = 0;
    for (auto const& pool : spawnPools)
    {
        std::vector<SpawnEntry> const& spawns = pool.second;
        if (spawns.size() < Config.MinPoolSize)
            continue;

        eligibleSpawns += spawns.size();
        float chance = 100.0f / static_cast<float>(Config.RatioDenominator);
        for (SpawnEntry const& spawn : spawns)
            if (roll_chance_f(chance))
                EliteSpawnEntries.insert(spawn);
    }

    BuildEliteAffixList();

    LOG_INFO("module", "[mod-diablo-elites] Selected {} elite spawns from {} eligible static spawns with {} affixes.",
        EliteSpawnEntries.size(), eligibleSpawns, EliteAffixes.size() * Config.AffixesPerElite);
}

class DiabloElitesWorldScript final : public WorldScript
{
public:
    DiabloElitesWorldScript() : WorldScript("DiabloElitesWorldScript") { }

    // Runs before the optional preload of all map grids, unlike OnStartup.
    void OnBeforeWorldInitialized() override
    {
        LoadConfig();
        if (!Config.Enabled)
        {
            EliteSpawnEntries.clear();
            EliteAffixes.clear();
            LOG_INFO("module", "[mod-diablo-elites] Disabled by configuration.");
            return;
        }

        BuildEliteSpawnList();
    }
};

class DiabloElitesCreatureScript final : public AllCreatureScript
{
public:
    DiabloElitesCreatureScript() : AllCreatureScript("DiabloElitesCreatureScript") { }

    void OnCreatureSelectLevel(CreatureTemplate const* /*creatureTemplate*/, Creature* creature) override
    {
        ClearCreatureAffixState(creature);
        ApplyCreatureStatAffix(creature);
        if (IsElite(creature))
            creature->CustomData.GetDefault<EliteCreatureState>(EliteStateKey)->CloneCheckPending = true;
    }

    void OnCreatureAddWorld(Creature* creature) override
    {
        if (!IsElite(creature))
            return;

        float nativeScale = creature->GetNativeObjectScale();
        if (nativeScale > 0.0f)
            creature->SetObjectScale(nativeScale * Config.SizeMultiplier);

        creature->SetFullHealth();
        creature->CustomData.GetDefault<EliteCreatureState>(EliteStateKey)->CloneCheckPending = true;
    }

    void OnAllCreatureUpdate(Creature* creature, uint32 diff) override
    {
        if (!Config.Enabled || !creature)
            return;

        if (HasActiveSanguinePools.load(std::memory_order_relaxed))
            UpdateSanguineUnit(creature, diff);

        UpdateBolsteringReset(creature, diff);

        if (Config.AffixesEnabled && IsElite(creature))
        {
            UpdateEliteClones(creature);
            UpdateEliteCombatAffixes(creature, diff);
        }
    }

    void OnCreatureRemoveWorld(Creature* creature) override
    {
        ClearCreatureAffixState(creature);
    }
};

class DiabloElitesUnitScript final : public UnitScript
{
public:
    DiabloElitesUnitScript()
        : UnitScript("DiabloElitesUnitScript", true, {UNITHOOK_ON_DAMAGE, UNITHOOK_MODIFY_PERIODIC_DAMAGE_AURAS_TICK, UNITHOOK_ON_UNIT_DEATH,
            UNITHOOK_ON_UNIT_ENTER_EVADE_MODE}) { }

    void OnDamage(Unit* attacker, Unit* /*victim*/, uint32& damage) override
    {
        if (!Config.Enabled || !damage || !attacker || !attacker->IsCreature())
            return;

        Creature* creature = attacker->ToCreature();
        if (creature->CustomData.Get<DataMap::Base>(CloneMarkerKey))
            damage = MultiplyAndClamp(damage, 0.5f);
        float const damagePct = GetStatBonusPct(creature).second;

        if (damagePct > 0.0f)
            damage = MultiplyAndClamp(damage, 1.0f + damagePct / 100.0f);

        uint32 bolsterStacks = 0;
        if (HasActiveBolstering.load(std::memory_order_relaxed))
        {
            std::lock_guard<std::mutex> lock(RuntimeStateMutex);
            auto itr = BolsteringCreatureStates.find(creature->GetGUID().GetRawValue());
            if (itr != BolsteringCreatureStates.end())
                bolsterStacks = itr->second.Stacks;
        }

        if (bolsterStacks && Config.BolsteringDamagePct > 0.0f)
            damage = MultiplyAndClamp(damage, 1.0f + Config.BolsteringDamagePct * bolsterStacks / 100.0f);
    }

    void OnUnitDeath(Unit* unit, Unit* /*killer*/) override
    {
        if (!Config.Enabled || !unit || !unit->IsCreature())
            return;

        Creature* creature = unit->ToCreature();
        if (IsElite(creature))
            HandleEliteDeath(creature);
    }

    void OnUnitEnterEvadeMode(Unit* unit, uint8 /*evadeReason*/) override
    {
        if (!Config.Enabled || !unit || !unit->IsCreature())
            return;

        Creature* creature = unit->ToCreature();
        ResetBolstering(creature);
        if (IsElite(creature))
            creature->CustomData.GetDefault<EliteCreatureState>(EliteStateKey)->CloneCheckPending = true;
    }

    void ModifyPeriodicDamageAurasTick(Unit* /*target*/, Unit* attacker, uint32& damage, SpellInfo const* spellInfo) override
    {
        if (!Config.Enabled || !damage || !spellInfo || spellInfo->Id != 57095)
            return;

        if (attacker && attacker->IsCreature() && IsElite(attacker->ToCreature()))
            damage = 0;
    }
};

class DiabloElitesPlayerScript final : public PlayerScript
{
public:
    DiabloElitesPlayerScript()
        : PlayerScript("DiabloElitesPlayerScript",
            {PLAYERHOOK_CAN_PLAYER_USE_PRIVATE_CHAT, PLAYERHOOK_ON_GIVE_EXP,
                PLAYERHOOK_ON_BEFORE_LOOT_MONEY, PLAYERHOOK_ON_UPDATE, PLAYERHOOK_ON_LOGOUT}) { }

    bool OnPlayerCanUseChat(Player* player, uint32 type, uint32 language, std::string& message,
        Player* receiver) override
    {
        if (language != LANG_ADDON || !std::string_view(message).starts_with("DEUI\t"))
            return true;

        if (!player || receiver != player || type != CHAT_MSG_WHISPER)
            return false;

        uint32 requestId = 0;
        if (ParseAddonQuery(message, requestId))
        {
            SendAddonTargetState(player, requestId);
            return false;
        }

        if (ParseAddonPlateScan(message, requestId) && AllowAddonPlateScan(player))
            SendAddonPlateStates(player, requestId);

        return false;
    }

    void OnPlayerGiveXP(Player* /*player*/, uint32& amount, Unit* victim, uint8 xpSource) override
    {
        if (!Config.Enabled || !amount || xpSource != XPSOURCE_KILL || !victim || !victim->IsCreature()
            || !IsElite(victim->ToCreature()))
            return;

        amount = MultiplyAndClamp(amount, Config.ExperienceMultiplier);
    }

    void OnPlayerBeforeLootMoney(Player* player, Loot* loot) override
    {
        if (!Config.Enabled || !player || !loot || !loot->gold || !loot->sourceWorldObjectGUID)
            return;

        Creature* creature = ObjectAccessor::GetCreature(*player, loot->sourceWorldObjectGUID);
        if (IsElite(creature))
            loot->gold = MultiplyAndClamp(loot->gold, Config.GoldMultiplier);
    }

    void OnPlayerUpdate(Player* player, uint32 diff) override
    {
        UpdatePlayerAffixes(player, diff);
    }

    void OnPlayerLogout(Player* player) override
    {
        if (!player)
            return;

        std::lock_guard<std::mutex> lock(RuntimeStateMutex);
        uint64 const guid = player->GetGUID().GetRawValue();
        AddonPlateScanTimes.erase(guid);
        SanguineTickTimers.erase(guid);
        BurstingPlayerStates.erase(guid);
        HasActiveBurstingPlayers.store(!BurstingPlayerStates.empty(), std::memory_order_relaxed);
    }
};

bool CanAnyoneSeeLoot(Player const* owner, LootItem const& item, ObjectGuid source)
{
    Group const* group = owner->GetGroup();
    if (!group)
        return item.AllowedForPlayer(owner, source);

    for (GroupReference const* itr = group->GetFirstMember(); itr != nullptr; itr = itr->next())
        if (Player const* member = itr->GetSource())
            if (item.AllowedForPlayer(member, source))
                return true;

    return false;
}

// Rolls the creature loot table again and keeps only the green, blue and purple items. Drop chances
// are left untouched, so the relative odds between items stay those of the database.
class DiabloElitesBonusLootScript final : public MiscScript
{
public:
    DiabloElitesBonusLootScript()
        : MiscScript("DiabloElitesBonusLootScript", {MISCHOOK_ON_AFTER_LOOT_TEMPLATE_PROCESS}) { }

    void OnAfterLootTemplateProcess(Loot* loot, LootTemplate const* tab, LootStore const& store, Player* lootOwner,
        bool personal, bool /*noEmptyError*/, uint16 lootMode) override
    {
        if (!Config.Enabled || Config.BonusQualityLootPct <= 0.0f || !loot || !tab || !lootOwner
            || &store != &LootTemplates_Creature)
            return;

        if (!IsElite(ObjectAccessor::GetCreature(*lootOwner, loot->sourceWorldObjectGUID)))
            return;

        // 100 = one extra roll, 250 = two extra rolls and a 50% chance of a third.
        uint32 rolls = static_cast<uint32>(Config.BonusQualityLootPct / 100.0f);
        if (roll_chance_f(Config.BonusQualityLootPct - rolls * 100.0f))
            ++rolls;

        for (uint32 i = 0; i < rolls && loot->items.size() < MAX_NR_LOOT_ITEMS; ++i)
        {
            Loot extra;
            extra.sourceWorldObjectGUID = loot->sourceWorldObjectGUID;
            extra.lootOwnerGUID = loot->lootOwnerGUID;
            tab->Process(extra, store, lootMode, lootOwner, 0, true, personal);

            for (LootItem& item : extra.items)
            {
                if (loot->items.size() >= MAX_NR_LOOT_ITEMS)
                    break;

                ItemTemplate const* itemTemplate = sObjectMgr->GetItemTemplate(item.itemid);
                if (!itemTemplate || itemTemplate->Quality < ITEM_QUALITY_UNCOMMON
                    || itemTemplate->Quality > ITEM_QUALITY_EPIC)
                    continue;

                item.itemIndex = loot->items.size();
                loot->items.push_back(item);

                // Same counting rule as Loot::AddItem.
                if (item.conditions.empty() && !itemTemplate->HasFlag(ITEM_FLAG_MULTI_DROP)
                    && CanAnyoneSeeLoot(lootOwner, item, loot->sourceWorldObjectGUID))
                    ++loot->unlootedCount;
            }
        }
    }
};

}

void AddSC_diablo_elites()
{
    new DiabloElitesWorldScript();
    new DiabloElitesCreatureScript();
    new DiabloElitesUnitScript();
    new DiabloElitesPlayerScript();
    new DiabloElitesBonusLootScript();
}

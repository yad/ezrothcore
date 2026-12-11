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
#include "Config.h"
#include "Creature.h"
#include "CreatureData.h"
#include "GlobalScript.h"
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
#include "UnitScript.h"
#include "WorldScript.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <set>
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
    float HealthMultiplier = 5.0f;
    float DamageMultiplier = 3.0f;
    float SizeMultiplier = 2.0f;
    float ExperienceMultiplier = 5.0f;
    uint32 LootQuantityMultiplier = 5;
    float RareEpicChanceMultiplier = 5.0f;
};

using SpawnEntry = std::pair<ObjectGuid::LowType, uint32>;
using SpawnPoolKey = std::tuple<uint16, uint32, uint32>;

DiabloElitesConfig Config;
std::set<SpawnEntry> EliteSpawnEntries;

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
    Config.HealthMultiplier = ReadBoundedOption<float>("DiabloElites.HealthMultiplier", 5.0f, 1.0f, 100.0f);
    Config.DamageMultiplier = ReadBoundedOption<float>("DiabloElites.DamageMultiplier", 3.0f, 1.0f, 100.0f);
    Config.SizeMultiplier = ReadBoundedOption<float>("DiabloElites.SizeMultiplier", 2.0f, 1.0f, 5.0f);
    Config.ExperienceMultiplier = ReadBoundedOption<float>("DiabloElites.ExperienceMultiplier", 5.0f, 1.0f, 100.0f);
    Config.LootQuantityMultiplier = ReadBoundedOption<uint32>("DiabloElites.LootQuantityMultiplier", 5, 1, 18);
    Config.RareEpicChanceMultiplier = ReadBoundedOption<float>("DiabloElites.RareEpicChanceMultiplier", 5.0f, 1.0f, 100.0f);
}

bool IsElite(Creature const* creature)
{
    return Config.Enabled && creature && creature->GetSpawnId()
        && EliteSpawnEntries.contains({creature->GetSpawnId(), creature->GetEntry()});
}

uint32 MultiplyAndClamp(uint32 value, float multiplier)
{
    double scaled = std::ceil(static_cast<double>(value) * multiplier);
    return static_cast<uint32>(std::min(scaled, static_cast<double>(std::numeric_limits<uint32>::max())));
}

void BuildEliteSpawnList()
{
    EliteSpawnEntries.clear();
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

            CreatureTemplate const* creatureTemplate = sObjectMgr->GetCreatureTemplate(entry);
            if (!creatureTemplate || creatureTemplate->rank != CREATURE_ELITE_NORMAL || creatureTemplate->npcflag
                || creatureTemplate->HasFlagsExtra(CREATURE_FLAG_EXTRA_TRIGGER))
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

    LOG_INFO("module", "[mod-diablo-elites] Selected {} elite spawns from {} eligible static spawns.",
        EliteSpawnEntries.size(), eligibleSpawns);
}

bool CanBeLootedByAnyGroupMember(LootItem const& item, Loot const& loot, Player* lootOwner)
{
    if (Group* group = lootOwner->GetGroup())
    {
        for (GroupReference* itr = group->GetFirstMember(); itr != nullptr; itr = itr->next())
            if (Player* member = itr->GetSource())
                if (item.AllowedForPlayer(member, loot.sourceWorldObjectGUID))
                    return true;

        return false;
    }

    return item.AllowedForPlayer(lootOwner, loot.sourceWorldObjectGUID);
}

uint32 GetLootPriority(ItemTemplate const* itemTemplate)
{
    if (itemTemplate->Quality == ITEM_QUALITY_EPIC)
        return 2;

    if (itemTemplate->Quality == ITEM_QUALITY_RARE)
        return 1;

    return 0;
}

struct ExtraLootStack
{
    uint32 Priority;
    LootItem Item;
};

class DiabloElitesWorldScript final : public WorldScript
{
public:
    DiabloElitesWorldScript() : WorldScript("DiabloElitesWorldScript") { }

    void OnStartup() override
    {
        LoadConfig();
        if (!Config.Enabled)
        {
            EliteSpawnEntries.clear();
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
        if (!IsElite(creature))
            return;

        uint32 baseHealth = creature->GetCreateHealth();
        if (!baseHealth)
            return;

        uint32 eliteHealth = MultiplyAndClamp(baseHealth, Config.HealthMultiplier);
        creature->SetCreateHealth(eliteHealth);
        creature->SetStatFlatModifier(UNIT_MOD_HEALTH, BASE_VALUE, static_cast<float>(eliteHealth));
        creature->UpdateAllStats();
        creature->SetFullHealth();
    }

    void OnCreatureAddWorld(Creature* creature) override
    {
        if (!IsElite(creature))
            return;

        float nativeScale = creature->GetNativeObjectScale();
        if (nativeScale > 0.0f)
            creature->SetObjectScale(nativeScale * Config.SizeMultiplier);

        creature->SetFullHealth();
    }
};

class DiabloElitesUnitScript final : public UnitScript
{
public:
    DiabloElitesUnitScript() : UnitScript("DiabloElitesUnitScript", true, {UNITHOOK_ON_DAMAGE}) { }

    void OnDamage(Unit* attacker, Unit* /*victim*/, uint32& damage) override
    {
        if (!Config.Enabled || !damage || !attacker || !attacker->IsCreature()
            || !IsElite(attacker->ToCreature()))
            return;

        damage = MultiplyAndClamp(damage, Config.DamageMultiplier);
    }
};

class DiabloElitesPlayerScript final : public PlayerScript
{
public:
    DiabloElitesPlayerScript() : PlayerScript("DiabloElitesPlayerScript", {PLAYERHOOK_ON_GIVE_EXP}) { }

    void OnPlayerGiveXP(Player* /*player*/, uint32& amount, Unit* victim, uint8 xpSource) override
    {
        if (!Config.Enabled || !amount || xpSource != XPSOURCE_KILL || !victim || !victim->IsCreature()
            || !IsElite(victim->ToCreature()))
            return;

        amount = MultiplyAndClamp(amount, Config.ExperienceMultiplier);
    }
};

class DiabloElitesLootChanceScript final : public GlobalScript
{
public:
    DiabloElitesLootChanceScript() : GlobalScript("DiabloElitesLootChanceScript", {GLOBALHOOK_ON_ITEM_ROLL}) { }

    bool OnItemRoll(Player const* player, LootStoreItem const* lootItem, float& chance, Loot& loot,
        LootStore const& store) override
    {
        if (!Config.Enabled || &store != &LootTemplates_Creature || !player || !lootItem || lootItem->reference
            || !loot.sourceWorldObjectGUID)
            return true;

        Creature* creature = ObjectAccessor::GetCreature(*player, loot.sourceWorldObjectGUID);
        if (!IsElite(creature))
            return true;

        ItemTemplate const* itemTemplate = sObjectMgr->GetItemTemplate(lootItem->itemid);
        if (itemTemplate && (itemTemplate->Quality == ITEM_QUALITY_RARE || itemTemplate->Quality == ITEM_QUALITY_EPIC))
            chance = std::min(chance * Config.RareEpicChanceMultiplier, 100.0f);

        return true;
    }
};

class DiabloElitesLootQuantityScript final : public MiscScript
{
public:
    DiabloElitesLootQuantityScript()
        : MiscScript("DiabloElitesLootQuantityScript", {MISCHOOK_ON_AFTER_LOOT_TEMPLATE_PROCESS}) { }

    void OnAfterLootTemplateProcess(Loot* loot, LootTemplate const* /*lootTemplate*/, LootStore const& store,
        Player* lootOwner, bool /*personal*/, bool /*noEmptyError*/, uint16 /*lootMode*/) override
    {
        if (!Config.Enabled || &store != &LootTemplates_Creature || !loot || !lootOwner || !loot->sourceWorldObjectGUID
            || Config.LootQuantityMultiplier <= 1)
            return;

        Creature* creature = ObjectAccessor::GetCreature(*lootOwner, loot->sourceWorldObjectGUID);
        if (!IsElite(creature))
            return;

        std::vector<ExtraLootStack> extraStacks;
        for (LootItem& item : loot->items)
        {
            ItemTemplate const* itemTemplate = sObjectMgr->GetItemTemplate(item.itemid);
            if (!itemTemplate || !item.count)
                continue;

            uint64 desiredCount = uint64(item.count) * Config.LootQuantityMultiplier;
            uint32 maxStackSize = itemTemplate->GetMaxStackSize();
            uint32 firstStackCount = static_cast<uint32>(std::min<uint64>(desiredCount, maxStackSize));
            uint64 remainingCount = desiredCount - firstStackCount;
            item.count = firstStackCount;

            while (remainingCount && loot->items.size() + extraStacks.size() < MAX_NR_LOOT_ITEMS)
            {
                LootItem extraItem = item;
                extraItem.count = static_cast<uint32>(std::min<uint64>(remainingCount, maxStackSize));
                extraStacks.push_back({GetLootPriority(itemTemplate), std::move(extraItem)});
                remainingCount -= extraStacks.back().Item.count;
            }

            if (remainingCount)
                LOG_WARN("module", "[mod-diablo-elites] Loot slot limit prevented full quantity bonus for elite spawn {}.",
                    creature->GetSpawnId());
        }

        std::stable_sort(extraStacks.begin(), extraStacks.end(), [](ExtraLootStack const& left, ExtraLootStack const& right)
        {
            return left.Priority > right.Priority;
        });

        for (ExtraLootStack& extraStack : extraStacks)
        {
            extraStack.Item.itemIndex = uint32(loot->items.size());
            loot->items.push_back(std::move(extraStack.Item));

            LootItem const& addedItem = loot->items.back();
            ItemTemplate const* itemTemplate = sObjectMgr->GetItemTemplate(addedItem.itemid);
            if (!itemTemplate || addedItem.needs_quest || !addedItem.conditions.empty()
                || itemTemplate->HasFlag(ITEM_FLAG_MULTI_DROP))
                continue;

            if (CanBeLootedByAnyGroupMember(addedItem, *loot, lootOwner))
                ++loot->unlootedCount;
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
    new DiabloElitesLootChanceScript();
    new DiabloElitesLootQuantityScript();
}

#include "Config.h"
#include "ScriptMgr.h"
#include "SpellAuraDefines.h"
#include "SpellInfo.h"

namespace
{
    constexpr uint32 SPELL_ROGUE_STEALTH = 1784; // Camouflage
    constexpr uint32 SPELL_DRUID_PROWL   = 5215; // Rôder
}

class StealthSpeedGlobalScript : public GlobalScript
{
public:
    StealthSpeedGlobalScript() : GlobalScript("StealthSpeedGlobalScript",
        { GLOBALHOOK_ON_LOAD_SPELL_CUSTOM_ATTR }) { }

    // Appelé une fois par sort au démarrage du worldserver
    void OnLoadSpellCustomAttr(SpellInfo* spell) override
    {
        if (spell->Id != SPELL_ROGUE_STEALTH && spell->Id != SPELL_DRUID_PROWL)
            return;

        if (!sConfigMgr->GetOption<bool>("StealthSpeed.Enable", true))
            return;

        for (auto& effect : spell->Effects)
        {
            if (effect.ApplyAuraName != SPELL_AURA_MOD_DECREASE_SPEED)
                continue;

            effect.Effect = 0;
            effect.ApplyAuraName = SPELL_AURA_NONE;
        }
    }
};

void AddStealthSpeedScripts()
{
    new StealthSpeedGlobalScript();
}

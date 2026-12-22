# mod-diablo-elites

Adds a Diablo-inspired elite chance to static creature spawns. At server startup, creatures are grouped by map, zone,
and template entry. Groups below `DiabloElites.MinPoolSize` are ignored; each remaining spawn has a
`1 / DiabloElites.RatioDenominator` chance to become an elite for that server uptime.

Elite state is kept in memory and is rerolled at the next startup. The module does not write to or alter the database.
Elite selection is limited to normal-rank creatures without NPC flags.

Only spawns selected as elites by the pool-size and ratio roll receive affixes. Fortified applies to selected
non-boss elites and Tyrannical to selected bosses. Tyrannical is also one of the random affixes of non-boss elites,
with the same odds as the others, and then stacks with Fortified. Defaults for each are +400% health and +200% damage.
Random affixes are not assigned to boss templates and are suppressed at runtime for dungeon bosses as well. Selected
elites additionally receive the configured size and XP multipliers. When their creature loot is generated, the loot
table is rolled again and only green, blue and purple items are kept (`DiabloElites.BonusQualityLootPct`). Quest loot,
skinning, and pickpocket loot are unaffected.

Each eligible non-boss elite is assigned a random, non-repeating affix set at startup. By default, it gets one of
Multiple Enemies, Enrage, Entangling Roots, Sanguine, Bursting, Bolstering, or Tyrannical. Multiple Enemies creates
three smaller copies (scale 1.5) that receive no affixes or rewards; missing copies are summoned again after a respawn
or an evade. Enrage and Entangling Roots use existing WotLK spells; Sanguine creates a 12-second area that damages
players and heals nearby selected elites; Bursting applies a stacking damage effect to players within 40 yards when
the elite dies; Bolstering empowers nearby selected elites when the elite dies, until they evade or stay out of combat
for 30 seconds. Affix count and effect values can be changed in the module configuration. The selected affixes remain
fixed until the next server restart. Runtime state is in memory only, and the module makes no database changes.

The module is enabled by default. Set `DiabloElites.Enable = 0` in its configuration file to disable it. Restart the
server to apply configuration changes.

## Client addon

The optional `addon/DiabloElitesUI` folder contains a WoW 3.3.5a addon. Copy `DiabloElitesUI` into the
client's `Interface/AddOns` directory. When the target is a server-selected elite, it shows a red-copper portrait
frame and an elite icon before the health bar, plus a subtitle listing its affixes. Use `/deui style retail` or
`/deui style forever` to switch between the two included frame styles; `/deui off` and `/deui on` toggle it.
When DragonUI is installed, the addon layers its portrait decoration and icon above DragonUI's target frame and
anchors the affix subtitle to DragonUI's target name.

The addon gets affixes from the server module. Its red-copper TGA frames are cropped and recolored:
Retail uses the elite cell from the RetailUI-derived `UnitFrames/uiunitframeboss2x.blp` sheet, while Forever uses the
standard-gold cell from WoW Forever's `Forever/uiunitframeboss2x.tga` sheet. The red-copper elite icon is copied from
DragonUI's `Textures/Nameplates/elite-icon.tga` and recolored. The addon packages only the
derived TGA assets; no DragonUI installation or code is required.

## Third-party attribution

The affix mechanics are adapted from
[Old-Man-Warcraft/mod-mythic-enhanced](https://github.com/Old-Man-Warcraft/mod-mythic-enhanced), primarily
`src/mythic_affix.h` and `src/mythic_affix.cpp`. The affix implementation is credited to `silviu20092`; relevant
upstream history includes commit
[`0025a68`](https://github.com/Old-Man-Warcraft/mod-mythic-enhanced/commit/0025a68cfbe37f73047bae5a5901cc1c6fd5ad90)
and later affix updates, including changes by AzerothCore Dev, in
[`7e315d3`](https://github.com/Old-Man-Warcraft/mod-mythic-enhanced/commit/7e315d3bc395b443ddfc30d38e461b5f6c26485c).
The adaptation removes Mythic+ database and instance-state dependencies. The upstream module is distributed under
the MIT License:

> Copyright (c) 2023 AzerothCore
>
> Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
> documentation files (the "Software"), to deal in the Software without restriction, including without limitation
> the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and
> to permit persons to whom the Software is furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all copies or substantial portions of
> the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
> THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
> TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
> SOFTWARE.

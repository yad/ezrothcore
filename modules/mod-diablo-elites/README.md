# mod-diablo-elites

Adds a Diablo-inspired elite chance to static creature spawns. At server startup, creatures are grouped by map, zone,
and template entry. Groups below `DiabloElites.MinPoolSize` are ignored; each remaining spawn has a
`1 / DiabloElites.RatioDenominator` chance to become an elite for that server uptime.

Elite state is kept in memory and is rerolled at the next startup. The module does not write to or alter the database.
Elite selection is limited to normal-rank creatures without NPC flags.

Only spawns selected as elites by the pool-size and ratio roll receive affixes. Fortified and Tyrannical replace the
previous custom health/damage multipliers: Fortified affects selected non-boss elites, while Tyrannical affects selected
bosses. Defaults are +400% health and +200% damage (equivalent to the former ×5 and ×3). Random affixes are not
assigned to boss templates and are suppressed at runtime for dungeon bosses as well. Selected elites additionally
receive the configured size and XP multipliers. Their normal creature loot favors epic and rare items by multiplying
their drop chances and increasing quantities. Extra item stacks are ordered epic first and rare second, and are limited
by the WotLK client's 18-slot loot window. Quest loot, skinning, and pickpocket loot are not multiplied.

Each eligible non-boss elite is assigned a random, non-repeating affix set at startup. By default, it gets one of
Multiple Enemies, Enrage, Entangling Roots, Sanguine, Bursting, or Bolstering. Multiple Enemies creates one copy by
default; the copy keeps the elite's size but receives no affixes or rewards. Enrage and Entangling Roots use existing
WotLK spells; Sanguine creates a 12-second area that damages players and heals nearby selected elites; Bursting applies
a stacking damage effect to players within 40 yards when the elite dies; Bolstering empowers nearby selected elites
when the elite dies. Affix count and effect values can be changed in the module configuration. The selected affixes
remain fixed until the next server restart. Runtime state is in memory only, and the module makes no database changes.

The module is enabled by default. Set `DiabloElites.Enable = 0` in its configuration file to disable it. Restart the
server to apply configuration changes.

## Client addon

The optional `addon/DiabloElitesUI` folder contains a standalone WoW 3.3.5a addon. Copy `DiabloElitesUI` into the
client's `Interface/AddOns` directory. When the target is a server-selected elite, it shows the built-in elite target
frame tinted red and a subtitle listing its affixes. Use `/deui style retail` or `/deui style forever` to switch its
visual style; `/deui off` and `/deui on` toggle it.

The addon gets affixes from the server module and uses the client's built-in UI texture. DragonUI's retail and WoW
Forever styles were visual inspiration; no DragonUI code or artwork is included.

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

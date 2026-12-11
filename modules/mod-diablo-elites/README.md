# mod-diablo-elites

Adds a Diablo-inspired elite chance to static creature spawns. At server startup, creatures are grouped by map, zone,
and template entry. Groups below `DiabloElites.MinPoolSize` are ignored; each remaining spawn has a
`1 / DiabloElites.RatioDenominator` chance to become an elite for that server uptime.

Elite state is kept in memory and is rerolled at the next startup. The module does not write to or alter the database.
Only normal-rank creatures without NPC flags are eligible.

Elites receive the configured health, damage, size, and XP multipliers. Their normal creature loot favors epic and rare
items by multiplying their drop chances and increasing quantities. Extra item stacks are ordered epic first and rare
second, and are limited by the WotLK client's 18-slot loot window. Quest loot, skinning, and pickpocket loot are not
multiplied.

The module is disabled by default. Set `DiabloElites.Enable = 1` in its configuration file and restart the server to
enable it or apply configuration changes.

# mod-rare-scout

Standalone AzerothCore module serving exact configured spawn positions for rank 4 rares, rank 2 rare elites, rank 3 world bosses and creature kills credited by `instance_encounters` to the separate WoW 3.3.5a RareScout addon.

The module reads the server World database tables creature, creature_template and instance_encounters at startup. Boss entries credited as creature kills by dungeon and raid encounters are sent with rank 5; rank 3 world bosses keep their own card rank. It responds to the RSCOUT protocol used by RareScout and the RCARDS protocol used by the independent CartesDesRares card-collection addon with the requested map's spawn positions, names, creature IDs and rank. The client pins these coordinates using Questie-335's map conversion and pin APIs.

Creature entries whose `creature_template.rank` is not rare can be added with the comma-separated `RareScout.ExtraCreatureEntries` setting. It defaults to `16379` (Spirit of the Damned), whose game-event spawns otherwise are omitted by the normal rare-rank filter. Apply the setting before starting the worldserver; this catalog is loaded at startup.

RareScout reports only rare spawn instances currently loaded on the player map instance, using their live server position; client polling refreshes this snapshot every two seconds. A dead spawn remains as a red marker at its last position until respawn. Names use the requesting player locale when AzerothCore has a creature translation. CartesDesRares awards cards when combat-log deaths match an entry in the map catalog. Bosses must be represented by a creature kill credit in `instance_encounters`. No Questie or mod-questie-bridge source files are modified.

After adding the module, rerun CMake from the AzerothCore build directory so the module is discovered, then build worldserver. Copy mod_rare_scout.conf.dist to the server's module configuration directory if you want to disable it.

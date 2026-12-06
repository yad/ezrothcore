# RareScout client addon

WoW 3.3.5a companion addon requiring Questie-335. It renders one skull for each loaded rare spawn at its current server position on the minimap and world map. Names use the player locale from AzerothCore, then Questie’s frFR NPC name when available. Dead rares remain marked with a red skull until they respawn.

Commands: /rarescout on, /rarescout off, /rarescout refresh, /rarescout status.

Questie converts the server world coordinates for zone, continent and minimap views. The client polls live positions every two seconds; only rare creatures currently loaded by the server are shown. A dead spawn keeps its last position until it respawns. Questie and mod-questie-bridge are not modified.

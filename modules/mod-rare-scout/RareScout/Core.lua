local PREFIX = "RSCOUT"
local PROTOCOL = "1"
local addon = CreateFrame("Frame", "RareScoutFrame")
local QuestieDB = QuestieLoader and QuestieLoader:ImportModule("QuestieDB")
local pins = {}
local minimapPins = {}
local worldPinPool = {}
local minimapPinPool = {}
local worldPinPoolIndex = 0
local minimapPinPoolIndex = 0
local playerUiMapID
local playerMapId
local cache = {}
local pending
local nextToken = 0
local requestedMap
local lastRequest = 0
local lastLivePoll = 0
local enabled = true

RareScoutDB = RareScoutDB or { enabled = true }

local function DecodeName(value)
    return (value:gsub("%%(%x%x)", function(hex)
        return string.char(tonumber(hex, 16))
    end))
end

local function CurrentMap()
    if not QuestieCompat or not QuestieCompat.GetCurrentUiMapID or not QuestieCompat.HBD then
        return nil
    end
    local uiMapID = QuestieCompat.GetCurrentUiMapID()
    local data = uiMapID and QuestieCompat.HBD.mapData[uiMapID]
    if not data or not data.instance then return nil end
    return uiMapID, data.instance
end

local function RequestMap(force, mapIdOverride)
    if not enabled or not IsAddOnLoaded("Questie-335") then return end
    local _, mapId = CurrentMap()
    mapId = mapIdOverride or mapId
    if not mapId then return end
    if not force and cache[mapId] then return end
    if not force and requestedMap == mapId and GetTime() - lastRequest < 5 then return end

    nextToken = (nextToken % 999999) + 1
    requestedMap = mapId
    lastRequest = GetTime()
    SendAddonMessage(PREFIX, "REQ~" .. PROTOCOL .. "~" .. mapId .. "~" .. nextToken,
        "WHISPER", UnitName("player"))
end

local function RemovePins()
    local api = QuestieCompat and QuestieCompat.HBDPins
    if api then
        for _, pin in ipairs(pins) do api:RemoveWorldMapIcon(addon, pin) end
    end
    wipe(pins)
    worldPinPoolIndex = 0
end

local function RankText(rank)
    if rank == 5 then return "Boss de donjon ou de raid" end
    if rank == 3 then return "Boss mondial" end
    if rank == 2 then return "Rare élite" end
    return "Rare"
end

local function LocalizedName(entry, fallback, serverLocalized)
    if serverLocalized and fallback and fallback ~= "" then return fallback end
    if GetLocale() == "frFR" and QuestieDB and QuestieDB.GetNPC then
        local ok, npc = pcall(QuestieDB.GetNPC, QuestieDB, entry)
        if ok and npc and npc.name and npc.name ~= "" then return npc.name end
    end
    return fallback or ("Créature #" .. tostring(entry))
end

local function Tooltip(pin)
    GameTooltip:SetOwner(pin, "ANCHOR_RIGHT")
    GameTooltip:SetText(pin.rareName or "Rare")
    GameTooltip:AddLine(RankText(pin.rareRank), 0.8, 0.8, 0.8)
    if pin.rareAlive then
        GameTooltip:AddLine("Vivant", 0.2, 1, 0.2)
    else
        GameTooltip:AddLine("Mort", 1, 0.15, 0.15)
    end
    GameTooltip:Show()
end

local function CreatePin(parent)
    local pin = CreateFrame("Button", nil, parent)
    pin:SetSize(9, 9)
    local icon = pin:CreateTexture(nil, "OVERLAY")
    icon:SetAllPoints(pin)
    icon:SetTexture("Interface\\TargetingFrame\\UI-RaidTargetingIcon_8")
    -- HBDPins shares the world-map/minimap pin collections with Questie. When
    -- Questie builds a clustered tooltip, it inspects every registered pin and
    -- expects the same fields as a Questie icon. Give ours a harmless data type
    -- so Questie can safely skip it instead of reporting "iconData is nil".
    pin.data = {
        Id = 0,
        Type = "rarescout",
        Name = "",
        IconScale = 0.5,
        GetIconScale = function() return 0.5 end,
    }
    pin.texture = icon
    -- Questie's map scaler calls this after resizing its own pins.
    pin.GlowUpdate = function() end
    icon.a, icon.r, icon.g, icon.b = 1, 1, 1, 1
    pin:SetScript("OnEnter", Tooltip)
    pin:SetScript("OnLeave", function() GameTooltip:Hide() end)
    return pin
end

local function UpdatePin(pin, rare)
    pin:SetSize(9, 9)
    pin.rareName = LocalizedName(rare.entry, rare.name, rare.serverLocalized)
    pin.rareRank = rare.rank
    pin.rareAlive = rare.alive
    pin.data.Id = rare.entry
    pin.data.Name = pin.rareName
    if rare.alive then
        pin.texture:SetVertexColor(1, 1, 1, 1)
        pin.texture.r, pin.texture.g, pin.texture.b, pin.texture.a = 1, 1, 1, 1
    else
        pin.texture:SetVertexColor(1, 0.12, 0.12, 1)
        pin.texture.r, pin.texture.g, pin.texture.b, pin.texture.a = 1, 0.12, 0.12, 1
    end
end
local Render
local function RemoveMinimapPins()
    local api = QuestieCompat and QuestieCompat.HBDPins
    if api then
        for _, pin in ipairs(minimapPins) do api:RemoveMinimapIcon(addon, pin) end
    end
    wipe(minimapPins)
    minimapPinPoolIndex = 0
end

local function RememberPlayerMap()
    local uiMapID, mapId
    if QuestieCompat and QuestieCompat.GetWorldMapUiMapContext then
        local _
        _, uiMapID = QuestieCompat.GetWorldMapUiMapContext()
    elseif not (WorldMapFrame and WorldMapFrame:IsVisible()) then
        uiMapID = QuestieCompat and QuestieCompat.GetCurrentUiMapID and QuestieCompat.GetCurrentUiMapID()
    end
    local mapData = uiMapID and QuestieCompat and QuestieCompat.HBD and QuestieCompat.HBD.mapData[uiMapID]
    if mapData then mapId = mapData.instance end
    if uiMapID and mapId and (uiMapID ~= playerUiMapID or mapId ~= playerMapId) then
        playerUiMapID, playerMapId = uiMapID, mapId
        RequestMap(true, mapId)
        Render()
    end
end
Render = function()
    RemovePins()
    RemoveMinimapPins()
    if not enabled then return end

    local api = QuestieCompat and QuestieCompat.HBDPins
    if not api then return end

    local continentFlag = HBD_PINS_WORLDMAP_SHOW_CONTINENT or 2

    if WorldMapFrame and WorldMapFrame:IsVisible() then
        local _, mapId = CurrentMap()
        local entries = mapId and cache[mapId]
        if entries then
            for _, rare in ipairs(entries) do
                worldPinPoolIndex = worldPinPoolIndex + 1
                local pin = worldPinPool[worldPinPoolIndex]
                if not pin then
                    pin = CreatePin(WorldMapButton)
                    worldPinPool[worldPinPoolIndex] = pin
                end
                UpdatePin(pin, rare)
                -- AzerothCore creature X/Y axes are reversed compared with Questie HBD world X/Y.
                api:AddWorldMapIconWorld(addon, pin, mapId, rare.y, rare.x, continentFlag)
                pins[#pins + 1] = pin
            end
        end
    end

    if playerMapId then
        local entries = cache[playerMapId]
        if entries then
            for _, rare in ipairs(entries) do
                minimapPinPoolIndex = minimapPinPoolIndex + 1
                local pin = minimapPinPool[minimapPinPoolIndex]
                if not pin then
                    pin = CreatePin(Minimap)
                    minimapPinPool[minimapPinPoolIndex] = pin
                end
                UpdatePin(pin, rare)
                api:AddMinimapIconWorld(addon, pin, playerMapId, rare.y, rare.x, false)
                minimapPins[#minimapPins + 1] = pin
            end
        end
    end
end
local function Split(text, separator)
    local fields = {}
    for field in (text .. separator):gmatch("(.-)" .. separator) do fields[#fields + 1] = field end
    return fields
end

local function Receive(message)
    local fields = Split(message, "~")
    if fields[1] == "BEGIN" and fields[2] == PROTOCOL then
        local token = tonumber(fields[3])
        local mapId = tonumber(fields[4])
        local partCount = tonumber(fields[5])
        local rowCount = tonumber(fields[6])
        if token and mapId and partCount and rowCount and partCount <= 1024 and rowCount <= 3000 then
            pending = { token = token, mapId = mapId, partCount = partCount, rowCount = rowCount, parts = {} }
        end
    elseif fields[1] == "PART" and fields[2] == PROTOCOL and pending then
        local token, index = tonumber(fields[3]), tonumber(fields[4])
        if token == pending.token and index and index >= 1 and index <= pending.partCount then
            pending.parts[index] = message:match("^PART~1~%d+~%d+~(.*)$") or ""
        end
    elseif fields[1] == "END" and fields[2] == PROTOCOL and pending then
        if tonumber(fields[3]) ~= pending.token then return end
        local records = {}
        local complete = true
        for i = 1, pending.partCount do
            local part = pending.parts[i]
            if not part then complete = false; break end
            for row in (part .. ";"):gmatch("(.-);") do
                if row ~= "" then
                    local col = Split(row, ",")
                    if #col == 8 then
                        records[#records + 1] = {
                            guid = tonumber(col[1]), entry = tonumber(col[2]), rank = tonumber(col[3]),
                            x = tonumber(col[4]), y = tonumber(col[5]), name = DecodeName(col[6]),
                            alive = col[7] == "1", serverLocalized = col[8] == "1",
                        }
                    end
                end
            end
        end
        if complete and #records == pending.rowCount then
            cache[pending.mapId] = records
            pending = nil
            Render()
        end
    end
end

addon:RegisterEvent("ADDON_LOADED")
addon:RegisterEvent("CHAT_MSG_ADDON")
addon:RegisterEvent("WORLD_MAP_UPDATE")
addon:RegisterEvent("WORLD_MAP_NAME_UPDATE")
addon:RegisterEvent("PLAYER_ENTERING_WORLD")
addon:RegisterEvent("ZONE_CHANGED_NEW_AREA")
addon:RegisterEvent("ZONE_CHANGED")
addon:RegisterEvent("ZONE_CHANGED_INDOORS")
addon:SetScript("OnEvent", function(_, event, ...)
    if event == "ADDON_LOADED" then
        local name = ...
        if name == "RareScout" then
            RareScoutDB = RareScoutDB or { enabled = true }
            enabled = RareScoutDB.enabled ~= false
            -- RegisterAddonMessagePrefix was added after 3.3.5a. WotLK
            -- delivers CHAT_MSG_ADDON without explicit prefix registration.
            if RegisterAddonMessagePrefix then
                RegisterAddonMessagePrefix(PREFIX)
            end
        end
    elseif event == "CHAT_MSG_ADDON" then
        local prefix, message = ...
        if prefix == PREFIX then Receive(message) end
    elseif event == "PLAYER_ENTERING_WORLD" or event == "ZONE_CHANGED_NEW_AREA" or event == "ZONE_CHANGED" or event == "ZONE_CHANGED_INDOORS" then
        RememberPlayerMap()
        Render()
    else
        local _, mapId = CurrentMap()
        if mapId ~= requestedMap then RequestMap(false) end
        Render()
    end
end)
SLASH_RARESCOUT1 = "/rarescout"
SlashCmdList.RARESCOUT = function(message)
    message = (message or ""):lower()
    if message == "off" then
        enabled = false
        RareScoutDB.enabled = false
        RemovePins()
        RemoveMinimapPins()
    elseif message == "on" then
        enabled = true
        RareScoutDB.enabled = true
        RequestMap(true, playerMapId)
        Render()
    elseif message == "refresh" then
        cache = {}
        RemovePins()
        RemoveMinimapPins()
        RequestMap(true, playerMapId)
    elseif message == "status" then
        local count = playerMapId and cache[playerMapId] and #cache[playerMapId] or 0
        DEFAULT_CHAT_FRAME:AddMessage(string.format("RareScout: actif=%s, instance=%s, spawns reçus=%d, mini-pins=%d", tostring(enabled), tostring(playerMapId), count, #minimapPins))
    else
        DEFAULT_CHAT_FRAME:AddMessage("RareScout: /rarescout on | off | refresh | status")
    end
end


local refreshElapsed = 0
addon:SetScript("OnUpdate", function(_, elapsed)
    refreshElapsed = refreshElapsed + elapsed
    if refreshElapsed < 2 then return end
    refreshElapsed = 0
    RememberPlayerMap()
    if playerMapId and GetTime() - lastLivePoll >= 2 then
        RequestMap(true, playerMapId)
        lastLivePoll = GetTime()
    end
end)

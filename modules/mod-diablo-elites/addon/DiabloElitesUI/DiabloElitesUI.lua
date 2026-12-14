local ADDON_NAME = "DiabloElitesUI"
local PREFIX = "DEUI"
local PROTOCOL = "1"
local MAX_REQUEST_ID = 999999
local NAMEPLATE_SCAN_INTERVAL = 1
local NAMEPLATE_REFRESH_INTERVAL = 0.25
local NAMEPLATE_ICON_SIZE = 22
local NAMEPLATE_ICON_TEXTURE = "Interface\\AddOns\\DiabloElitesUI\\Textures\\elite_icon_red_copper.tga"
local NORMAL_TARGET_FRAME_TEXTURE = "Interface\\TargetingFrame\\UI-TargetingFrame"
local addon = CreateFrame("Frame")
local requestId = 0
local nameplateRequestId = 0
local nameplateScanElapsed = 0
local nameplateRefreshElapsed = 0
local activeAffixCodes
local activeNameplateEliteCounters = {}
local pendingNameplateRequestId
local pendingNameplateEliteCounters
local overlayFrame
local titleText
local targetFrameTexture
local targetPortrait
local portraitDecoration
local eliteIcon
local targetFrameHooked

DiabloElitesUIDB = DiabloElitesUIDB or { enabled = true, style = "retail" }

local LABELS = {
    frFR = {
        ELITE = "ÉLITE",
        F = "Fortifié",
        T = "Tyrannique",
        M = "Multiples",
        E = "Enragé",
        R = "Racines",
        S = "Sanguin",
        B = "Explosion",
        O = "Renforcement",
    },
    enUS = {
        ELITE = "ELITE",
        F = "Fortified",
        T = "Tyrannical",
        M = "Multiple",
        E = "Enrage",
        R = "Roots",
        S = "Sanguine",
        B = "Bursting",
        O = "Bolstering",
    },
}

local STYLES = {
    retail = {
        frame = { 0.95, 0.32, 0.20, 1.0 },
        text = { 1.0, 0.80, 0.52 },
        font = "GameFontNormalSmall",
        portraitTexture = "Interface\\AddOns\\DiabloElitesUI\\Textures\\retail_bronze.tga",
        portraitWidth = 80,
        portraitHeight = 79,
        portraitTexCoords = { 0.1875, 0.8125, 0.19140625, 0.80859375 },
        portraitX = 4.75,
        portraitY = -0.25,
    },
    forever = {
        frame = { 0.88, 0.29, 0.16, 1.0 },
        text = { 1.0, 0.86, 0.60 },
        font = "GameFontHighlightSmall",
        portraitTexture = "Interface\\AddOns\\DiabloElitesUI\\Textures\\forever_bronze.tga",
        portraitWidth = 100,
        portraitHeight = 100,
        portraitTexCoords = { 0.109375, 0.890625, 0.109375, 0.890625 },
        portraitX = 5.25,
        portraitY = -1.5,
    },
}

local function Print(message)
    DEFAULT_CHAT_FRAME:AddMessage("|cffc58a43Diablo Elites:|r " .. message)
end

local function GetLabels()
    return LABELS[GetLocale()] or LABELS.enUS
end

local function GetStyle()
    return STYLES[DiabloElitesUIDB.style] or STYLES.retail
end

local function IsDragonUILoaded()
    return type(IsAddOnLoaded) == "function" and IsAddOnLoaded("DragonUI")
end

local function GetDragonUINameplates()
    local nameplates = _G.DragonUI and _G.DragonUI.Nameplates
    if not nameplates or not nameplates.module or not nameplates.module.applied then
        return nil
    end
    return nameplates
end

local function GetNameplateGUIDCounter(guid)
    if type(guid) ~= "string" then
        return nil
    end

    local hex = string.match(guid, "([%x]+)$")
    if not hex or #hex < 6 then
        return nil
    end

    return string.format("%08X", tonumber(string.sub(hex, -6), 16))
end

local function HideNameplateEliteIcon(plateData)
    if plateData and plateData._diabloElitesIcon then
        plateData._diabloElitesIcon:Hide()
    end
end

local function ShowNameplateEliteIcon(nameplates, plateData)
    local hp = plateData.minaHp
    if not hp then
        HideNameplateEliteIcon(plateData)
        return
    end

    local cfg = nameplates.config.GetCfg()
    if cfg.showEliteIcon == false or plateData._questElite then
        HideNameplateEliteIcon(plateData)
        return
    end

    local icon = plateData._diabloElitesIcon
    if not icon then
        icon = hp:CreateTexture(nil, "OVERLAY", nil, 7)
        plateData._diabloElitesIcon = icon
    elseif icon.SetParent and icon:GetParent() ~= hp then
        icon:SetParent(hp)
    end

    icon:SetTexture(NAMEPLATE_ICON_TEXTURE)
    icon:SetTexCoord(0, 1, 0, 1)
    icon:SetSize(NAMEPLATE_ICON_SIZE, NAMEPLATE_ICON_SIZE)
    icon:ClearAllPoints()
    if nameplates.config.IsRetailSkin() then
        local _, barHeight = nameplates.config.GetBarRefSize()
        local gap = math.max(2, math.floor(4 * barHeight / 20 + 0.5))
        icon:SetPoint("RIGHT", hp, "LEFT", -gap, cfg.eliteIconOffsetY or 0)
    else
        icon:SetPoint("LEFT", hp, "LEFT", -20, nameplates.layout.GetNameOverlayIconY())
    end
    icon:Show()
end

local function UpdateNameplateEliteIcons()
    local nameplates = GetDragonUINameplates()
    local plates = nameplates and nameplates.module.plates
    if not plates then
        return
    end

    for _, plateData in pairs(plates) do
        local counter = GetNameplateGUIDCounter(plateData.guid)
        if counter then
            plateData._diabloElitesCounter = counter
            plateData._diabloElitesName = plateData.name
        elseif plateData._diabloElitesName and plateData._diabloElitesName == plateData.plateName then
            counter = plateData._diabloElitesCounter
        else
            plateData._diabloElitesCounter = nil
            plateData._diabloElitesName = nil
        end
        if counter and activeNameplateEliteCounters[counter] then
            ShowNameplateEliteIcon(nameplates, plateData)
        else
            HideNameplateEliteIcon(plateData)
        end
    end
end

local function BuildTitle()
    local labels = GetLabels()
    local names = {}
    for code in string.gmatch(activeAffixCodes or "", "[^,]+") do
        if labels[code] then
            table.insert(names, labels[code])
        end
    end

    if #names == 0 then
        return ""
    end

    return table.concat(names, "  |  ")
end

local function ApplyAppearance()
    if not titleText then
        return
    end

    local title = DiabloElitesUIDB.enabled and activeAffixCodes ~= nil
        and UnitExists("target") and BuildTitle()
    if not title then
        titleText:Hide()
        if portraitDecoration then
            portraitDecoration:Hide()
        end
        if eliteIcon then
            eliteIcon:Hide()
        end
        if targetFrameTexture and not IsDragonUILoaded() then
            targetFrameTexture:SetVertexColor(1, 1, 1, 1)
        end
        return
    end

    local style = GetStyle()
    if targetFrameTexture and not IsDragonUILoaded() then
        targetFrameTexture:SetTexture(NORMAL_TARGET_FRAME_TEXTURE)
        targetFrameTexture:SetVertexColor(unpack(style.frame))
    end
    if overlayFrame and TargetFrame then
        overlayFrame:SetFrameLevel(TargetFrame:GetFrameLevel() + 10)
    end
    if portraitDecorationFrame and TargetFrame then
        portraitDecorationFrame:SetFrameLevel(TargetFrame:GetFrameLevel() + 4)
    end
    if portraitDecoration and targetPortrait then
        local portraitSize = math.max(targetPortrait:GetWidth(), targetPortrait:GetHeight())
        if portraitSize > 0 then
            portraitDecoration:SetTexture(style.portraitTexture)
            portraitDecoration:SetTexCoord(unpack(style.portraitTexCoords))
            portraitDecoration:ClearAllPoints()
            portraitDecoration:SetPoint("CENTER", targetPortrait, "CENTER", style.portraitX, style.portraitY)
            portraitDecoration:SetSize(style.portraitWidth, style.portraitHeight)
            portraitDecoration:Show()
        end
    end
    if eliteIcon then
        eliteIcon:Show()
    end

    titleText:SetFontObject(_G[style.font])
    titleText:SetTextColor(unpack(style.text))
    titleText:SetText(title)
    titleText:SetWidth(math.max(145, titleText:GetStringWidth()))
    titleText:Show()
end

local function InitializeTargetFrame()
    if not TargetFrame or titleText then
        return
    end

    targetFrameTexture = TargetFrameTextureFrameTexture
    targetPortrait = _G.TargetFramePortrait
    overlayFrame = CreateFrame("Frame", nil, TargetFrame)
    overlayFrame:SetAllPoints(TargetFrame)
    overlayFrame:SetFrameStrata(TargetFrame:GetFrameStrata())
    overlayFrame:SetFrameLevel(TargetFrame:GetFrameLevel() + 10)

    titleText = overlayFrame:CreateFontString(nil, "OVERLAY", "GameFontNormalSmall")
    local anchorFrame = _G.TargetFrameManaBar or _G.TargetFrameHealthBar
    if anchorFrame then
        titleText:SetPoint("TOPLEFT", anchorFrame, "BOTTOMLEFT", -30, -4)
    else
        titleText:SetPoint("TOPLEFT", TargetFrame, "BOTTOMLEFT", 6, 18)
    end
    titleText:SetWidth(145)
    titleText:SetHeight(14)
    titleText:SetJustifyH("RIGHT")
    titleText:Hide()


    if targetPortrait then
        portraitDecorationFrame = CreateFrame("Frame", nil, TargetFrame)
        portraitDecorationFrame:SetAllPoints(TargetFrame)
        portraitDecorationFrame:SetFrameStrata(TargetFrame:GetFrameStrata())
        portraitDecorationFrame:SetFrameLevel(TargetFrame:GetFrameLevel() + 4)
        portraitDecoration = portraitDecorationFrame:CreateTexture(nil, "OVERLAY", nil, 7)
        portraitDecoration:Hide()
    end

    local targetHealthBar = _G.TargetFrameHealthBar
    if targetHealthBar then
        eliteIcon = overlayFrame:CreateTexture(nil, "OVERLAY", nil, 7)
        eliteIcon:SetTexture("Interface\\AddOns\\DiabloElitesUI\\Textures\\elite_icon_red_copper.tga")
        eliteIcon:SetSize(22, 22)
        eliteIcon:SetPoint("RIGHT", targetHealthBar, "LEFT", -3, 0)
        eliteIcon:Hide()
    end

    if not targetFrameHooked and type(TargetFrame_Update) == "function" and hooksecurefunc then
        hooksecurefunc("TargetFrame_Update", function(frame)
            if frame == TargetFrame then
                ApplyAppearance()
            end
        end)
        targetFrameHooked = true
    end

    ApplyAppearance()
end

local function ResetTargetFrame()
    if TargetFrame and type(TargetFrame_Update) == "function" then
        TargetFrame_Update(TargetFrame)
    elseif targetFrameTexture and not IsDragonUILoaded() then
        targetFrameTexture:SetTexture("Interface\\TargetingFrame\\UI-TargetingFrame")
        targetFrameTexture:SetVertexColor(1, 1, 1, 1)
    end
    ApplyAppearance()
end

local function RequestTargetState()
    activeAffixCodes = nil
    InitializeTargetFrame()
    ResetTargetFrame()

    requestId = (requestId % MAX_REQUEST_ID) + 1
    if not DiabloElitesUIDB.enabled or not UnitExists("target") then
        return
    end

    SendAddonMessage(PREFIX, "QUERY~" .. PROTOCOL .. "~" .. requestId, "WHISPER", UnitName("player"))
end

local function ReceiveTargetState(message)
    local fields = {}
    for field in (message .. "~"):gmatch("(.-)~") do
        table.insert(fields, field)
    end

    if fields[2] ~= PROTOCOL or tonumber(fields[3]) ~= requestId then
        return
    end

    if fields[1] == "STATE" and fields[4] and UnitExists("target") then
        activeAffixCodes = fields[4]
    else
        activeAffixCodes = nil
    end

    InitializeTargetFrame()
    ApplyAppearance()
end

local function RequestNameplateEliteState()
    if not DiabloElitesUIDB.enabled or not GetDragonUINameplates() then
        return
    end

    nameplateRequestId = (nameplateRequestId % MAX_REQUEST_ID) + 1
    pendingNameplateRequestId = nameplateRequestId
    pendingNameplateEliteCounters = {}
    SendAddonMessage(PREFIX, "SCAN~" .. PROTOCOL .. "~" .. nameplateRequestId, "WHISPER", UnitName("player"))
end

local function ReceiveNameplateEliteState(message)
    local fields = {}
    for field in (message .. "~"):gmatch("(.-)~") do
        table.insert(fields, field)
    end

    local responseId = tonumber(fields[3])
    if fields[1] ~= "PLATES" or fields[2] ~= PROTOCOL
        or responseId ~= nameplateRequestId or responseId ~= pendingNameplateRequestId then
        return
    end

    for counter in (fields[5] or ""):gmatch("[^,]+") do
        local numericCounter = tonumber(counter)
        if numericCounter and numericCounter >= 0 and numericCounter <= 0xFFFFFF then
            pendingNameplateEliteCounters[string.format("%08X", numericCounter)] = true
        end
    end

    if fields[4] == "1" then
        activeNameplateEliteCounters = pendingNameplateEliteCounters
        pendingNameplateEliteCounters = nil
        pendingNameplateRequestId = nil
        UpdateNameplateEliteIcons()
    end
end

addon:RegisterEvent("ADDON_LOADED")
addon:RegisterEvent("PLAYER_LOGIN")
addon:RegisterEvent("PLAYER_ENTERING_WORLD")
addon:RegisterEvent("PLAYER_TARGET_CHANGED")
addon:RegisterEvent("CHAT_MSG_ADDON")
addon:SetScript("OnEvent", function(_, event, ...)
    if event == "ADDON_LOADED" then
        local name = ...
        if name ~= ADDON_NAME then
            return
        end

        DiabloElitesUIDB.enabled = DiabloElitesUIDB.enabled ~= false
        if not STYLES[DiabloElitesUIDB.style] then
            DiabloElitesUIDB.style = "retail"
        end
        if RegisterAddonMessagePrefix then
            RegisterAddonMessagePrefix(PREFIX)
        end
    elseif event == "PLAYER_LOGIN" or event == "PLAYER_ENTERING_WORLD" then
        InitializeTargetFrame()
        RequestTargetState()
        if event == "PLAYER_ENTERING_WORLD" then
            RequestNameplateEliteState()
        end
    elseif event == "PLAYER_TARGET_CHANGED" then
        RequestTargetState()
    elseif event == "CHAT_MSG_ADDON" then
        local prefix, message = ...
        if prefix == PREFIX then
            if string.match(message or "", "^PLATES~") then
                ReceiveNameplateEliteState(message)
            else
                ReceiveTargetState(message)
            end
        end
    end
end)

addon:SetScript("OnUpdate", function(_, elapsed)
    if not DiabloElitesUIDB.enabled or not GetDragonUINameplates() then
        nameplateScanElapsed = 0
        return
    end

    nameplateRefreshElapsed = nameplateRefreshElapsed + elapsed
    if nameplateRefreshElapsed >= NAMEPLATE_REFRESH_INTERVAL then
        nameplateRefreshElapsed = 0
        UpdateNameplateEliteIcons()
    end

    nameplateScanElapsed = nameplateScanElapsed + elapsed
    if nameplateScanElapsed >= NAMEPLATE_SCAN_INTERVAL then
        nameplateScanElapsed = nameplateScanElapsed % NAMEPLATE_SCAN_INTERVAL
        RequestNameplateEliteState()
    end
end)

SLASH_DIABLOELITESUI1 = "/deui"
SlashCmdList.DIABLOELITESUI = function(message)
    local command, value = string.match((message or ""):lower(), "^(%S*)%s*(%S*)$")
    if command == "on" then
        DiabloElitesUIDB.enabled = true
        RequestTargetState()
    elseif command == "off" then
        DiabloElitesUIDB.enabled = false
        activeAffixCodes = nil
        activeNameplateEliteCounters = {}
        pendingNameplateEliteCounters = nil
        pendingNameplateRequestId = nil
        ResetTargetFrame()
        UpdateNameplateEliteIcons()
    elseif command == "style" and STYLES[value] then
        DiabloElitesUIDB.style = value
        ApplyAppearance()
    elseif command == "status" then
        Print("actif=" .. tostring(DiabloElitesUIDB.enabled) .. ", style=" .. DiabloElitesUIDB.style)
    else
        Print("utilisation: /deui on | off | style retail | style forever | status")
    end
end

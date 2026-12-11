local ADDON_NAME = "DiabloElitesUI"
local PREFIX = "DEUI"
local PROTOCOL = "1"
local MAX_REQUEST_ID = 999999
local ELITE_FRAME_TEXTURE = "Interface\\TargetingFrame\\UI-TargetingFrame-Elite"
local addon = CreateFrame("Frame")
local requestId = 0
local activeAffixCodes
local titleText
local targetFrameTexture
local targetFrameHooked

DiabloElitesUIDB = DiabloElitesUIDB or { enabled = true, style = "retail" }

local LABELS = {
    frFR = {
        ELITE = "ÉLITE",
        F = "Fortifié",
        T = "Tyrannique",
        M = "Ennemis multiples",
        E = "Enragé",
        R = "Racines entravantes",
        S = "Sanguin",
        B = "Explosion",
        O = "Renforcement",
    },
    enUS = {
        ELITE = "ELITE",
        F = "Fortified",
        T = "Tyrannical",
        M = "Multiple Enemies",
        E = "Enrage",
        R = "Entangling Roots",
        S = "Sanguine",
        B = "Bursting",
        O = "Bolstering",
    },
}

local STYLES = {
    retail = {
        frame = { 1.0, 0.18, 0.10, 1.0 },
        text = { 1.0, 0.70, 0.48 },
        font = "GameFontNormalSmall",
    },
    forever = {
        frame = { 0.88, 0.24, 0.10, 1.0 },
        text = { 1.0, 0.82, 0.40 },
        font = "GameFontHighlightSmall",
    },
}

local function Print(message)
    DEFAULT_CHAT_FRAME:AddMessage("|cffff4030Diablo Elites:|r " .. message)
end

local function GetLabels()
    return LABELS[GetLocale()] or LABELS.enUS
end

local function GetStyle()
    return STYLES[DiabloElitesUIDB.style] or STYLES.retail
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
        return labels.ELITE
    end

    return labels.ELITE .. "  |  " .. table.concat(names, "  |  ")
end

local function ApplyAppearance()
    if not titleText then
        return
    end

    local title = DiabloElitesUIDB.enabled and UnitExists("target") and BuildTitle()
    if not title then
        titleText:Hide()
        if targetFrameTexture then
            targetFrameTexture:SetVertexColor(1, 1, 1, 1)
        end
        return
    end

    local style = GetStyle()
    if targetFrameTexture then
        targetFrameTexture:SetTexture(ELITE_FRAME_TEXTURE)
        targetFrameTexture:SetVertexColor(unpack(style.frame))
    end

    titleText:SetFontObject(_G[style.font])
    titleText:SetTextColor(unpack(style.text))
    titleText:SetText(title)
    titleText:Show()
end

local function InitializeTargetFrame()
    if not TargetFrame or titleText then
        return
    end

    targetFrameTexture = TargetFrameTextureFrameTexture
    titleText = TargetFrame:CreateFontString(nil, "OVERLAY", "GameFontNormalSmall")
    if TargetFrame.name then
        titleText:SetPoint("TOPLEFT", TargetFrame.name, "BOTTOMLEFT", 0, -1)
    else
        titleText:SetPoint("TOPLEFT", TargetFrame, "TOPLEFT", 106, -28)
    end
    titleText:SetWidth(145)
    titleText:SetHeight(14)
    titleText:SetJustifyH("LEFT")
    titleText:Hide()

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
    elseif targetFrameTexture then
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
    elseif event == "PLAYER_TARGET_CHANGED" then
        RequestTargetState()
    elseif event == "CHAT_MSG_ADDON" then
        local prefix, message = ...
        if prefix == PREFIX then
            ReceiveTargetState(message)
        end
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
        ResetTargetFrame()
    elseif command == "style" and STYLES[value] then
        DiabloElitesUIDB.style = value
        ApplyAppearance()
    elseif command == "status" then
        Print("actif=" .. tostring(DiabloElitesUIDB.enabled) .. ", style=" .. DiabloElitesUIDB.style)
    else
        Print("utilisation: /deui on | off | style retail | style forever | status")
    end
end

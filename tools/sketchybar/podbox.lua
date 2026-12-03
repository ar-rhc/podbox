-- SketchyBar item for the podbox iPod: what is playing, with a popup of
-- controls. Draft: copy to ~/.config/sketchybar/items_lua/podbox.lua and add
-- require("items_lua.podbox") to items_lua/init.lua.
-- Needs the player in USB Mode Charge with USB Serial Log on, and no other
-- program (devconsole.py) holding its serial port.
local settings = require("settings")

local CMD = "/Users/alex/Developer/opensource/podbox/tools/podcmd.sh"

local pod = sbar.add("item", "podbox", {
  position = "center",
  icon = { string = "􀑪", font = { family = settings.font.text, style = "Regular", size = 14.0 } },
  label = { font = { family = settings.font.text, style = "Semibold", size = 13.0 } },
  drawing = false,
  update_freq = 5,
  updates = "on",
  popup = { height = 35, background = { border_width = 0 } },
})

local function short(s, n)
  if #s > n then return s:sub(1, n) .. "…" end
  return s
end

local function update()
  sbar.exec(CMD .. " now", function(out)
    local state, elapsed, length, _, title, artist =
      tostring(out):match("^now (%d) (%d+) (%d+) (%-?%d+)\t([^\t]*)\t([^\t]*)")
    if not state or state == "0" then
      pod:set({ drawing = false })
      return
    end
    local label = short(title, 24)
    if artist ~= "" then label = label .. " - " .. short(artist, 16) end
    pod:set({
      icon = { string = state == "2" and "􀊘" or "􀊖" },
      label = { string = label },
      drawing = true,
    })
  end)
end

pod:subscribe({ "routine", "forced", "system_woke" }, update)

local function send(cmd)
  sbar.exec(CMD .. " " .. cmd, function() update() end)
end

pod:subscribe("mouse.clicked", function() send("toggle") end)
pod:subscribe("mouse.scrolled", function(env)
  local d = tonumber(env.SCROLL_DELTA) or 0
  if d ~= 0 then send("vol " .. (d > 0 and "1" or "-1")) end
end)

-- Popup: the other controls, opened by hovering
local rows = {
  { name = "podbox.prev", icon = "􀊎", label = "Previous", cmd = "prev" },
  { name = "podbox.next", icon = "􀊌", label = "Next", cmd = "next" },
  { name = "podbox.volup", icon = "􀊩", label = "Volume up", cmd = "vol 2" },
  { name = "podbox.voldn", icon = "􀊡", label = "Volume down", cmd = "vol -2" },
}
for _, r in ipairs(rows) do
  local row = sbar.add("item", r.name, {
    position = "popup.podbox",
    icon = { string = r.icon },
    label = { string = r.label },
  })
  row:subscribe("mouse.clicked", function() send(r.cmd) end)
end

pod:subscribe("mouse.entered", function()
  pod:set({ popup = { drawing = true } })
end)
pod:subscribe("mouse.exited.global", function()
  pod:set({ popup = { drawing = false } })
end)

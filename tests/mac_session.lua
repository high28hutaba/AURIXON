-- SPDX-License-Identifier: GPL-3.0-or-later
-- Only on a disposable runner, in an empty DAW instance.
local root = assert(os.getenv("AURIXON_MAC_CHECK"))

local log = assert(io.open(root.."/session.log", "w"))
local function say(line)
  log:write(line.."\n")
  log:flush()
end
say("Started "..reaper.GetAppVersion().." profile "..reaper.GetResourcePath())
local function macro(track)
  for i=0,reaper.TrackFX_GetNumParams(track,0)-1 do
    local _,label=reaper.TrackFX_GetParamName(track,0,i)
    if label=="Macro 1" then return i end
  end
  error("Macro 1 missing")
end
local function check(format)
  local path=root.."/"..format..".rpp"
  assert(not reaper.file_exists(path))
  reaper.Main_OnCommand(40859,0) -- New project tab
  assert(reaper.CountTracks(0)==0 and reaper.IsProjectDirty(0)==0)
  reaper.InsertTrackAtIndex(0,false)
  local track=reaper.GetTrack(0,0)
  say("Loading "..format)
  assert(reaper.TrackFX_AddByName(track,format.."i: AURIXON",false,-1)==0,"Not found: "..format)
  local ok, name=reaper.TrackFX_GetFXName(track,0)
  say(name)
  assert(ok and name:match("^"..format.."i?:") and name:find("AURIXON"))
  local idx=macro(track)
  assert(reaper.TrackFX_SetParamNormalized(track,0,idx,0.375))
  local item=reaper.CreateNewMIDIItemInProj(track,0,2,false)
  local take=reaper.GetActiveTake(item)
  local function ppq(t) return reaper.MIDI_GetPPQPosFromProjTime(take,t) end
  assert(reaper.MIDI_InsertNote(take,false,false,ppq(.1),ppq(.65),0,60,90,true))
  reaper.MIDI_Sort(take)
  reaper.GetSetProjectInfo_String(0,"RENDER_FILE",root,true)
  reaper.GetSetProjectInfo_String(0,"RENDER_PATTERN",format,true)
  reaper.GetSetProjectInfo_String(0,"RENDER_FORMAT","ZXZhdxgAAQ==",true)
  reaper.GetSetProjectInfo(0,"RENDER_BOUNDSFLAG",1,true)
  reaper.GetSetProjectInfo(0,"RENDER_CHANNELS",2,true)
  reaper.GetSetProjectInfo(0,"RENDER_SRATE",48000,true)
  reaper.Main_SaveProjectEx(0,path,8)
  assert(reaper.file_exists(path))
  reaper.Main_OnCommand(40859,0)
  reaper.Main_openProject("noprompt:"..path)
  local restored=assert(reaper.GetTrack(0,0))
  assert(reaper.TrackFX_GetCount(restored)==1 and not reaper.TrackFX_GetOffline(restored,0))
  local value=reaper.TrackFX_GetParamNormalized(restored,0,macro(restored))
  say("Restored Macro 1 = "..value)
  assert(math.abs(value-.375)<.0001)
  local _,notes=reaper.MIDI_CountEvts(reaper.GetActiveTake(reaper.GetTrackMediaItem(restored,0)))
  assert(notes==1)
  say(format.." reopened")
end
assert(reaper.CountTracks(0)==0 and reaper.IsProjectDirty(0)==0)
for _,format in ipairs({"VST3","AU"}) do
  local ok,reason=xpcall(function() check(format) end,debug.traceback)
  if not ok then say(reason) end
end
say("Finished")
log:close()
if reaper.IsProjectDirty(0)==0 then reaper.defer(function() reaper.Main_OnCommand(40004,0) end) end

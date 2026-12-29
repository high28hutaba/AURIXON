-- Run from a blank, dedicated REAPER instance. Never replace a user's active project.
local root = assert(os.getenv('AURIXON_TEST_DIR')) .. '/'
local mode = os.getenv('AURIXON_REAPER_VALIDATION')
local format = os.getenv('AURIXON_REAPER_FORMAT') or 'VST3'
assert(format == 'VST3' or format == 'AU')
local au = format == 'AU'
if au then assert(reaper.GetOS():match('OSX') or reaper.GetOS():match('macOS'), 'AU requires macOS') end
assert(mode == 'original' or mode == 'candidate' or mode == 'reopened')
assert(reaper.CountTracks(0) == 0 and reaper.IsProjectDirty(0) == 0)
local _, current = reaper.EnumProjects(-1, '')
assert(current == '', 'Use a new, unsaved project')
for _, ext in ipairs({'.log', '.rpp', '.chunk'}) do
  assert(not reaper.file_exists(root..mode..ext), 'Use a fresh test directory')
end
local log = assert(io.open(root .. mode .. '.log', 'w'))
local function note(value)
  log:write(tostring(value) .. '\n')
  log:flush()
end
local function param(track, fx, wanted)
  for i = 0, reaper.TrackFX_GetNumParams(track, fx) - 1 do
    local _, name = reaper.TrackFX_GetParamName(track, fx, i)
    if name == wanted then return i end
  end
  error('Missing parameter: ' .. wanted)
end
local function baseline()
  reaper.InsertTrackAtIndex(0, false)
  local track = reaper.GetTrack(0, 0)
  local fx = reaper.TrackFX_AddByName(track, au and 'AUi: AURIXON' or 'VST3i: AURIXON (AURIXON)', false, -1)
  if fx < 0 and not au then fx = reaper.TrackFX_AddByName(track, 'VST3i: AURIXON', false, -1) end
  assert(fx >= 0, 'Cannot load baseline AURIXON')
  for index = 0, reaper.TrackFX_GetNumParams(track, fx) - 1 do
    local _, name = reaper.TrackFX_GetParamName(track, fx, index)
    if name:match('^Oscillator [2345] Switch$') or name:match('^Sampler? [0-9]? ?Switch$') then
      reaper.TrackFX_SetParamNormalized(track, fx, index, 0)
    end
  end
  reaper.TrackFX_SetParamNormalized(track, fx, param(track, fx, 'Oscillator 1 Switch'), 1.0)
  reaper.TrackFX_SetParamNormalized(track, fx, param(track, fx, 'Oscillator 1 Destination'), 1.0)
  reaper.TrackFX_SetParamNormalized(track, fx, param(track, fx, 'Oscillator 1 Transpose'), 0.5625)
  reaper.TrackFX_SetParamNormalized(track, fx, param(track, fx, 'Envelope 1 Attack'), 0.04)
  reaper.TrackFX_SetParamNormalized(track, fx, param(track, fx, 'Envelope 1 Release'), 0.14)
  reaper.SetTempoTimeSigMarker(0, -1, 0.0, -1, -1, 113, 4, 4, false)
  reaper.SetTempoTimeSigMarker(0, -1, 1.10, -1, -1, 137, 0, 0, false)
  local env = assert(reaper.GetFXEnvelope(track, fx, param(track, fx, 'Oscillator 1 Level'), true))
  reaper.DeleteEnvelopePointRange(env, -1, 10)
  for _, point in ipairs({{0.0,.31},{.26,.62},{.63,.42},{1.24,.76},{1.64,.28}}) do
    assert(reaper.InsertEnvelopePoint(env, point[1], point[2], 0, 0, false, true))
  end
  reaper.Envelope_SortPoints(env)
  local item = reaper.CreateNewMIDIItemInProj(track, 0, 2.0, false)
  local take = assert(reaper.GetActiveTake(item))
  for _, n in ipairs({{.018,.28,48},{.073,.56,55},{.291,.65,60},{.612,.92,63},
                      {.941,1.24,52},{1.228,1.64,57},{1.601,1.88,67}}) do
    local ppq = function(t) return reaper.MIDI_GetPPQPosFromProjTime(take,t) end
    assert(reaper.MIDI_InsertNote(take, false, false, ppq(n[1]),ppq(n[2]),0,n[3],105,true))
  end
  reaper.MIDI_Sort(take)
end
local function verify()
  local track = assert(reaper.GetTrack(0,0))
  assert(reaper.TrackFX_GetCount(track)==1)
  assert(not reaper.TrackFX_GetOffline(track,0), 'FX did not load')
  local ok, identity=reaper.TrackFX_GetNamedConfigParm(track,0,'fx_ident')
  local found,name = reaper.TrackFX_GetFXName(track,0)
  assert(found and name:find('AURIXON') and name:match(au and '^AUi?:' or '^VST3i?:'), name)
  assert(ok and (identity:find('AURIXON') or (au and identity:find('Aurx'))), identity)
  local value = reaper.TrackFX_GetParamNormalized(track,0,param(track,0,'Oscillator 1 Transpose'))
  assert(math.abs(value-.5625)<.004, 'Saved transpose: '..value)
  local env = assert(reaper.GetFXEnvelope(track,0,param(track,0,'Oscillator 1 Level'),false))
  assert(reaper.CountEnvelopePoints(env)==5)
  for i,p in ipairs({{0.0,.31},{.26,.62},{.63,.42},{1.24,.76},{1.64,.28}}) do
    local exists, time, level = reaper.GetEnvelopePoint(env,i-1)
    assert(exists and math.abs(time-p[1])<.001 and math.abs(level-p[2])<.001)
  end
  note('Tempo markers: '..reaper.CountTempoTimeSigMarkers(0))
  assert(reaper.CountTempoTimeSigMarkers(0)==2)
  local _, notes = reaper.MIDI_CountEvts(reaper.GetActiveTake(reaper.GetTrackMediaItem(track,0)))
  assert(notes==7)
  local take = reaper.GetActiveTake(reaper.GetTrackMediaItem(track,0))
  for i,pitch in ipairs({48,55,60,63,52,57,67}) do
    local exists, _, _, _, _, _, key, velocity = reaper.MIDI_GetNote(take,i-1)
    assert(exists and key==pitch and velocity==105)
  end
  for i,bpm in ipairs({113,137}) do
    local exists, _, _, _, tempo = reaper.GetTempoTimeSigMarker(0, i-1)
    assert(exists and math.abs(tempo-bpm)<.001)
  end
  note(identity .. ' / ' .. reaper.TrackFX_GetNumParams(track,0) .. ' parameters')
  local expected = tonumber(os.getenv('AURIXON_EXPECT_PARAMS'))
  assert(expected and reaper.TrackFX_GetNumParams(track,0)==expected,'Unexpected build')
end
local ok, reason=xpcall(function()
  local source = (au and mode=='reopened') and 'candidate.rpp' or 'original.rpp'
  if mode=='original' then baseline() else reaper.Main_openProject('noprompt:'..root..source) end
  if not au and mode=='reopened' then
    local file=assert(io.open(root..'reopened.input','rb'))
    local chunk=file:read('*a')
    file:close()
    assert(reaper.TrackFX_SetNamedConfigParm(reaper.GetTrack(0,0),0,'vst_chunk',chunk))
  end
  reaper.Main_SaveProjectEx(0, root..mode..'.rpp', 8)
  note('saved project')
  verify()
  -- AU state belongs to the project file. vst_chunk is VST-specific.
  if au then return end
  local ok,chunk = reaper.TrackFX_GetNamedConfigParm(reaper.GetTrack(0,0),0,'vst_chunk')
  assert(ok)
  local file = assert(io.open(root..mode..'.chunk', 'wb')) file:write(chunk) file:close()
end, debug.traceback)
if not ok then note(reason) else note('PASS') end
log:close()
if os.getenv('AURIXON_TEST_QUIT')=='1' and reaper.IsProjectDirty(0)==0 then
  reaper.defer(function() reaper.Main_OnCommand(40004,0) end)
end

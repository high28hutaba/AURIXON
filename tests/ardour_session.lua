-- SPDX-License-Identifier: GPL-3.0-or-later
-- Run each half with a fresh Ardour engine to verify persistent session state.
local path, action = arg[1], arg[2]
local format = arg[3] or "VST3"
assert(format == "VST3" or format == "AudioUnit")
local kind = assert(ARDOUR.PluginType[format], "plugin format not supported in this Ardour build")
local track = "Synth"
if action == "create" then
    create_session(path, "SessionTest", 48000)
    assert(Session, "session creation failed")
    local info = ARDOUR.LuaAPI.new_plugin_info("AURIXON", kind)
    assert(info and not info:isnil(), "AURIXON missing from the "..format.." cache")
    print("Found", info.name, info.unique_id)
    local input = ARDOUR.ChanCount(ARDOUR.DataType.midi(), 1)
    local output = ARDOUR.ChanCount(ARDOUR.DataType.audio(), 2)
    Session:new_midi_track(input, output, false, info, nil, nil, 1, track, 0,
                           ARDOUR.TrackMode.Normal, false, false)
else
    assert(action == "reopen")
    load_session(path, "SessionTest")
end
assert(Session, "failed to load session")
local route = Session:route_by_name(track)
assert(route and not route:isnil(), "missing MIDI track")
local insert = route:nth_plugin(0):to_insert()
assert(insert and not insert:isnil(), "instrument is missing")
local instrument = insert:plugin(0)
assert(instrument and not instrument:isnil(), "failed to instantiate "..format)
print("Loaded", format, instrument:name(), instrument:parameter_count())
assert(instrument:name() == "AURIXON" and instrument:parameter_count() > 1000)
local macro
for index=0,instrument:parameter_count()-1 do
    local id = instrument:nth_parameter(index, true)
    if instrument:parameter_label(id) == "Macro 1" then
        macro = index
        break
    end
end
assert(macro, "Macro 1 not found")
if action == "create" then
    assert(ARDOUR.LuaAPI.set_plugin_insert_param(insert, macro, 0.375))
end
sleep(0.3)
local value = ARDOUR.LuaAPI.get_plugin_insert_param(insert, macro, true)
print("Macro 1", value)
assert(math.abs(value - 0.375) < 1e-5, "incorrect macro state")
local function note(status,velocity)
    local bytes = C.ByteVector()
    bytes:add({status, 60, velocity})
    assert(route:to_track():to_midi_track():write_immediate_event(Evoral.EventType.MIDI_EVENT, bytes:size(), bytes:to_array()))
end
route:to_track():monitoring_control():set_value(1, PBD.GroupControlDisposition.NoGroup)
route:set_meter_point(ARDOUR.MeterPoint.MeterPostFader)
local origin = ARDOUR.TransportRequestSource.TRS_UI
Session:request_roll(origin)
sleep(0.25)
local meter = route:peak_meter()
print("Engine", AudioEngine:running(),AudioEngine:processed_samples(), route:n_outputs():n_audio())
print("Track, insert and meter active", route:active(), insert:active(),meter:active())
meter:reset_max()
sleep(0.15)
note(144, 90)
sleep(0.4)
note(128, 0)
print('Engine after note',AudioEngine:processed_samples())
local peak = ARDOUR.MeterType.MeterMaxPeak
-- PeakMeter numbers the MIDI lanes before the audio channels.
local inputs = meter:input_streams()
print("Meter inputs", inputs:n_midi(), inputs:n_audio())
assert(inputs:n_audio() == 2)
for ch=0,1 do
    local level = meter:meter_level(inputs:n_midi() + ch, peak)
    print("Channel", ch, "dB", level)
    assert(level > -90 and level < 12, "unexpected output level")
end
sleep(1.0)
meter:reset_max()
sleep(0.25)
for ch=0,1 do
    local tail = meter:meter_level(inputs:n_midi() + ch, peak)
    print("After release", ch, "dB", tail)
    assert(tail < -85, "note still sounding after release")
end
Session:request_stop(false,false,origin)
sleep(0.2)
if action == "create" then
    assert(Session:save_state("", false, false, false, false, false) == 0)
end
print("AURIXON " .. action .. " passed")

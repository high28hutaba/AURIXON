-- SPDX-License-Identifier: GPL-3.0-or-later
-- Run each half with a fresh Ardour engine to verify persistent session state.
local path, action = arg[1], arg[2]
local track = "Synth"
if action == "create" then
    create_session(path, "SessionTest", 48000)
    assert(Session, "session creation failed")
    local info = ARDOUR.LuaAPI.new_plugin_info("AURIXON", ARDOUR.PluginType.VST3)
    assert(info and not info:isnil(), "AURIXON missing from the VST3 cache")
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
assert(instrument and not instrument:isnil(), "failed to instantiate VST3")
print("Loaded", instrument:name(), instrument:parameter_count())
assert(instrument:name() == "AURIXON" and instrument:parameter_count() > 1000)
if action == "create" then
    assert(Session:save_state("", false, false, false, false, false) == 0)
end
print("AURIXON " .. action .. " passed")

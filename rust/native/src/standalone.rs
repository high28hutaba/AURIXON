// SPDX-License-Identifier: GPL-3.0-or-later
//! Same processor, panel and library as the native VST3. Only the device layer differs.
use crate::{bridge::Monitor, editor, library, panel::Model, process::Instrument};
use cpal::traits::{DeviceTrait, HostTrait, StreamTrait};
use std::sync::{
    atomic::{AtomicBool, Ordering},
    mpsc::{sync_channel, Receiver},
    Arc,
};
type Error = Box<dyn std::error::Error>;
struct Audio {
    instrument: Arc<Instrument>,
    monitor: Arc<Monitor>,
    events: Receiver<[u8; 3]>,
    overflow: Arc<AtomicBool>,
}
impl Audio {
    fn fill<T: cpal::Sample + cpal::FromSample<f32>>(
        &self,
        out: &mut [T],
        channels: usize,
        rate: f32,
    ) {
        let mut l = [0.; 128];
        let mut r = [0.; 128];
        for chunk in out.chunks_mut(128 * channels) {
            let count = chunk.len() / channels;
            self.instrument.output(
                &self.monitor,
                rate,
                self.events.try_iter().take(512),
                self.overflow.swap(false, Ordering::AcqRel),
                &mut l[..count],
                &mut r[..count],
            );
            for (i, frame) in chunk.chunks_exact_mut(channels).enumerate() {
                frame.fill(T::EQUILIBRIUM);
                if channels == 1 {
                    frame[0] = T::from_sample(((l[i] + r[i]) * 0.5).clamp(-1., 1.));
                } else {
                    frame[0] = T::from_sample(l[i].clamp(-1., 1.));
                    frame[1] = T::from_sample(r[i].clamp(-1., 1.));
                }
            }
        }
    }
    fn open<T: cpal::SizedSample + cpal::FromSample<f32>>(
        self,
        device: &cpal::Device,
        cfg: &cpal::StreamConfig,
    ) -> Result<cpal::Stream, cpal::BuildStreamError> {
        let channels = cfg.channels as usize;
        let rate = cfg.sample_rate.0 as f32;
        device.build_output_stream(
            cfg,
            move |data: &mut [T], _| self.fill(data, channels, rate),
            |e| eprintln!("Output stream error: {e}"),
            None,
        )
    }
}
pub fn run() -> Result<(), Error> {
    let instrument = Arc::new(Instrument::default());
    let model = Arc::new(Model::default());
    let monitor = Arc::new(Monitor::default());
    monitor.instrument.set(Arc::downgrade(&instrument)).ok();
    model.connect(monitor.clone());
    let (tx, events) = sync_channel(512);
    let overflow = Arc::new(AtomicBool::default());
    let audio = Audio {
        instrument: instrument.clone(),
        monitor,
        events,
        overflow: overflow.clone(),
    };
    if std::env::args().nth(1).as_deref() == Some("--self-test") {
        // Offline: no access to the user's audio devices, MIDI or documents.
        let mut samples = vec![0f32; 48000];
        tx.send([0x90, 60, 100])?;
        audio.fill(&mut samples, 2, 48000.);
        if samples.iter().any(|x| !x.is_finite()) || !samples.iter().any(|x| x.abs() > 0.001) {
            return Err("MIDI render failed".into());
        }
        tx.send([0x80, 60, 0])?;
        audio.fill(&mut samples, 2, 48000.);
        if audio
            .monitor
            .notes
            .iter()
            .any(|x| x.load(Ordering::Relaxed) != 0)
        {
            return Err("Key did not release".into());
        }
        println!("AURIXON standalone MIDI and stereo render passed");
        return Ok(());
    }
    if let Some(root) = library::root() {
        for file in [
            "User/Presets/default.aurixon",
            "Factory/Init/default.aurixon",
            "factory/Init/default.aurixon",
        ] {
            let path = root.join(file);
            if !path.is_file() {
                continue;
            }
            if let Ok(ready) = library::prepare(library::Kind::Preset, &path, 0, Arc::default()) {
                let doc = ready.patch.document.clone();
                if instrument.install(ready) {
                    model.restore(doc);
                    break;
                }
            }
        }
    }
    let host = cpal::default_host();
    let device = host
        .default_output_device()
        .ok_or("No default output device")?;
    let output = device.default_output_config()?;
    let cfg = output.config();
    let stream = match output.sample_format() {
        cpal::SampleFormat::F32 => audio.open::<f32>(&device, &cfg),
        cpal::SampleFormat::I16 => audio.open::<i16>(&device, &cfg),
        cpal::SampleFormat::U16 => audio.open::<u16>(&device, &cfg),
        cpal::SampleFormat::I32 => audio.open::<i32>(&device, &cfg),
        cpal::SampleFormat::F64 => audio.open::<f64>(&device, &cfg),
        _ => return Err("Unsupported output format".into()),
    }?;
    let mut connections = Vec::new();
    if let Ok(input) = midir::MidiInput::new("AURIXON") {
        for port in input.ports() {
            let Ok(input) = midir::MidiInput::new("AURIXON") else {
                continue;
            };
            let send = tx.clone();
            let err = overflow.clone();
            if let Ok(connection) = input.connect(
                &port,
                "AURIXON",
                move |_, msg, _| {
                    if let [status, a, extra @ ..] = msg {
                        let (status, a) = (*status, *a);
                        if extra.is_empty() && status & 0xf0 != 0xd0 {
                            return;
                        }
                        let b = extra.first().copied().unwrap_or(0);
                        if matches!(status & 0xf0, 0x80 | 0x90 | 0xa0 | 0xb0 | 0xd0 | 0xe0)
                            && send.try_send([status, a, b]).is_err()
                        {
                            err.store(true, Ordering::Release);
                        }
                    }
                },
                (),
            ) {
                connections.push(connection);
            }
        }
    }
    stream.play()?;
    editor::desktop(instrument.values.clone(), model)?;
    drop(connections);
    drop(stream);
    Ok(())
}

// SPDX-License-Identifier: GPL-3.0-or-later
// FIR coefficients and playback padding ported from sample_source.cpp
// (Copyright 2013-2019 Matt Tytel).

use std::slice;

const PAD: usize = 4;
const MIN_LEVEL_SIZE: usize = 4;

const UP: [f32; 52] = [
    -0.000159813115702086552469274316479186382,
    0.000225405365781280835058009159865832771,
    -0.000378616814007205900686342525673921955,
    0.000594907533596884547516525643118256994,
    -0.000890530515941817101682742574553230952,
    0.001284040046393844676508866342601322685,
    -0.001796543223638378920792302295694753411,
    0.002451862103068884121692683208948437823,
    -0.003276873018553504678107568537370752892,
    0.004302012661141991003987961050825106213,
    -0.005561976429934398571952591794342879439,
    0.007097105459677621741576558633823879063,
    -0.008955232561651555595050311353588767815,
    0.011195057708851860467369476737076183781,
    -0.013890548104646217864033275191104621626,
    0.017139719620821350365424962092220084742,
    -0.021077036318492142763503238711564335972,
    0.025897497908177177783350941808748757467,
    -0.03189749744607761616776997470878995955,
    0.039555400754278852160084056777122896165,
    -0.049699764879031965714162311087420675904,
    0.063901297378209126476278356676630210131,
    -0.08553732517833501081128133591846562922,
    0.123410206086688845061871688812971115112,
    -0.209837893291539345774765479291090741754,
    0.63582677174146173815216798175242729485,
    0.63582677174146173815216798175242729485,
    -0.209837893291539345774765479291090741754,
    0.123410206086688845061871688812971115112,
    -0.08553732517833501081128133591846562922,
    0.063901297378209126476278356676630210131,
    -0.049699764879031965714162311087420675904,
    0.039555400754278852160084056777122896165,
    -0.03189749744607761616776997470878995955,
    0.025897497908177177783350941808748757467,
    -0.021077036318492142763503238711564335972,
    0.017139719620821350365424962092220084742,
    -0.013890548104646217864033275191104621626,
    0.011195057708851860467369476737076183781,
    -0.008955232561651555595050311353588767815,
    0.007097105459677621741576558633823879063,
    -0.005561976429934398571952591794342879439,
    0.004302012661141991003987961050825106213,
    -0.003276873018553504678107568537370752892,
    0.002451862103068884121692683208948437823,
    -0.001796543223638378920792302295694753411,
    0.001284040046393844676508866342601322685,
    -0.000890530515941817101682742574553230952,
    0.000594907533596884547516525643118256994,
    -0.000378616814007205900686342525673921955,
    0.000225405365781280835058009159865832771,
    -0.000159813115702086552469274316479186382,
];

const DOWN: [f32; 55] = [
    -0.0013796309221920304,
    -0.0008322130675804714,
    0.0030100376204235577,
    0.00666031332700994,
    0.0040620073330527315,
    -0.003019073425031439,
    -0.004450269579432283,
    0.0030526281279541555,
    0.007614361286489334,
    -0.000546514301955849,
    -0.010099270019478761,
    -0.003465846383906444,
    0.011760981765402261,
    0.009402148654924303,
    -0.011429260748035207,
    -0.016935843679984037,
    0.008026778073943279,
    0.025557280950428782,
    -0.0002093220301655805,
    -0.03448379812688787,
    -0.013983156365753766,
    0.04279770831566429,
    0.03889228625534586,
    -0.049566024787935245,
    -0.09025827224454164,
    0.05398926693924448,
    0.31285587793730246,
    0.4444714418837066,
    0.31285587793730246,
    0.05398926693924448,
    -0.09025827224454164,
    -0.049566024787935245,
    0.03889228625534586,
    0.04279770831566429,
    -0.013983156365753766,
    -0.03448379812688787,
    -0.0002093220301655805,
    0.025557280950428782,
    0.008026778073943279,
    -0.016935843679984037,
    -0.011429260748035207,
    0.009402148654924303,
    0.011760981765402261,
    -0.003465846383906444,
    -0.010099270019478761,
    -0.000546514301955849,
    0.007614361286489334,
    0.0030526281279541555,
    -0.004450269579432283,
    -0.003019073425031439,
    0.0040620073330527315,
    0.00666031332700994,
    0.0030100376204235577,
    -0.0008322130675804714,
    -0.0013796309221920304,
];

#[repr(C)]
struct SampleLevel {
    play: *const f32,
    looping: *const f32,
}

struct SampleBuffers {
    // The exported view remains valid for the lifetime of these allocations.
    _storage: Vec<(Box<[f32]>, Box<[f32]>)>,
    view: Vec<SampleLevel>,
}

#[inline]
fn filter(signal: &[f32], center: usize, before: usize, taps: &[f32]) -> f32 {
    let start = center.saturating_sub(before);
    let offset = start + before - center;
    let samples = &signal[start..][..(taps.len() - offset).min(signal.len() - start)];
    samples
        .iter()
        .zip(&taps[offset..])
        .fold(0.0, |total, (sample, tap)| total + tap * sample)
}

fn filter_loop(signal: &[f32], center: usize) -> f32 {
    let radius = DOWN.len() / 2;
    if center >= radius && center + radius < signal.len() {
        return filter(signal, center, radius, &DOWN);
    }
    let first = center as isize - radius as isize;
    DOWN.iter().enumerate().fold(0.0, |total, (index, tap)| {
        let wrapped = (first + index as isize).rem_euclid(signal.len() as isize) as usize;
        total + tap * signal[wrapped]
    })
}

impl SampleBuffers {
    fn new(signal: &[f32]) -> Self {
        let length = signal.len();
        let mut base = vec![0.0; length + 2 * PAD];
        base[PAD..PAD + length].copy_from_slice(signal);
        let mut base_loop = base.clone();
        for i in 0..PAD {
            base_loop[i] = base_loop[length + i];
            base_loop[length + PAD + i] = base_loop[PAD + i];
        }

        let mut above = vec![0.0; 2 * length + 2 * PAD];
        for (index, pair) in above[PAD..PAD + 2 * length].chunks_exact_mut(2).enumerate() {
            pair[0] = signal[index];
            pair[1] = filter(signal, index, UP.len() / 2 - 1, &UP);
        }
        let mut levels = vec![
            (above.clone().into_boxed_slice(), above.into_boxed_slice()),
            (base.into_boxed_slice(), base_loop.into_boxed_slice()),
        ];
        let mut current = length;
        while current >= MIN_LEVEL_SIZE {
            let next = current.div_ceil(2);
            let mut play = vec![0.0; next + 2 * PAD];
            let mut looping = vec![0.0; next + 2 * PAD];
            let (prev, prev_loop) = levels.last().unwrap();
            for index in 0..next {
                play[PAD + index] =
                    filter(&prev[PAD..PAD + current], 2 * index, DOWN.len() / 2, &DOWN);
                looping[PAD + index] = filter_loop(&prev_loop[PAD..PAD + current], 2 * index);
            }
            // Keep the original interpolation guards, including their values at short loop boundaries.
            for i in 0..PAD {
                looping[i] = prev_loop[next + i];
                looping[next + PAD + i] = looping[PAD + i];
            }
            levels.push((play.into_boxed_slice(), looping.into_boxed_slice()));
            current = next;
        }

        let view = levels
            .iter()
            .map(|(play, looping)| SampleLevel {
                play: play.as_ptr(),
                looping: looping.as_ptr(),
            })
            .collect();
        Self {
            _storage: levels,
            view,
        }
    }
}

/// # Safety
/// A nonempty buffer must be valid for `length` samples for the duration of the call.
#[no_mangle]
unsafe extern "C" fn aurixon_sample_buffers_create(
    samples: *const f32,
    length: usize,
) -> *mut SampleBuffers {
    let samples = if length == 0 {
        &[]
    } else {
        unsafe { slice::from_raw_parts(samples, length) }
    };
    Box::into_raw(Box::new(SampleBuffers::new(samples)))
}

/// # Safety
/// `buffers` is a live handle and `count` points to a writable `usize`.
#[no_mangle]
unsafe extern "C" fn aurixon_sample_buffers_levels(
    buffers: *const SampleBuffers,
    count: *mut usize,
) -> *const SampleLevel {
    let buffers = unsafe { &*buffers };
    unsafe { count.write(buffers.view.len()) };
    buffers.view.as_ptr()
}

/// # Safety
/// A non-null handle must have been returned by `aurixon_sample_buffers_create` and be exclusively owned.
#[no_mangle]
unsafe extern "C" fn aurixon_sample_buffers_destroy(buffers: *mut SampleBuffers) {
    if !buffers.is_null() {
        drop(unsafe { Box::from_raw(buffers) });
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn odd_length_source_keeps_the_guards_for_looping_and_ordinary_playback() {
        let samples = [0.1, 0.2, 0.3, 0.4, 0.5];
        let buffers = SampleBuffers::new(&samples);
        let levels = buffers._storage;
        assert_eq!(
            levels.iter().map(|level| level.0.len()).collect::<Vec<_>>(),
            [18, 13, 11]
        );
        assert_eq!(&levels[1].0[PAD..PAD + samples.len()], &samples);
        assert_eq!(&levels[1].1[..PAD], &samples[1..]);
        assert_eq!(&levels[1].1[PAD + samples.len()..], &samples[..PAD]);
        assert_eq!(levels[0].0, levels[0].1);
        assert_eq!(levels[0].0[PAD + 4], samples[2]);
        assert_eq!(&levels[2].1[..PAD], &levels[1].1[3..7]);
        assert_ne!(levels[2].0[PAD], levels[2].1[PAD]);
    }
}

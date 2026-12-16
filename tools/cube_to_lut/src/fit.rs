use std::array::from_fn;

type Color = [f64; 3];
const STAGE: [[f64; 5]; 3] = [
    [0.239843, 0.331296, 0.400057, 0.472137, 0.562284],
    [0.118729, 0.214534, 0.307203, 0.404471, 0.511949],
    [0.150815, 0.199588, 0.235375, 0.276303, 0.343614],
];
const JPEG: [f64; 5] = [0., 0.25, 0.5, 0.75, 1.];
const SLOTS: [usize; 32] = [
    24, 25, 26, 27, 28, 29, 30, 31, 23, 22, 21, 20, 19, 18, 17, 16, 0, 1, 2, 3, 4, 5, 6, 7, 15, 14,
    13, 12, 11, 10, 9, 8,
];

struct Cube {
    size: usize,
    low: Color,
    high: Color,
    nodes: Vec<Color>,
}

fn number(word: &str) -> Result<f64, String> {
    word.parse::<f64>()
        .ok()
        .filter(|v| v.is_finite())
        .ok_or_else(|| format!("无效数值 {word}"))
}

impl Cube {
    fn parse(text: &str) -> Result<Self, String> {
        let mut size = 0usize;
        let mut low = [0.; 3];
        let mut high = [1.; 3];
        let mut nodes = Vec::new();
        for (line_no, line) in text.trim_start_matches('\u{feff}').lines().enumerate() {
            let mut words = line.split('#').next().unwrap().split_whitespace();
            let Some(tag) = words.next() else { continue };
            if tag == "TITLE" && nodes.is_empty() {
                continue;
            }
            if tag.starts_with("LUT_1D") {
                return Err("仅支持独立 3D LUT".into());
            }
            match (tag, words.next(), words.next(), words.next(), words.next()) {
                ("LUT_3D_SIZE", Some(n), None, None, None) if size == 0 => {
                    size = n.parse().unwrap_or(0);
                    if !(2..=65).contains(&size) {
                        return Err("3D LUT 边长应在 2 到 65 之间".into());
                    }
                }
                ("LUT_3D_INPUT_RANGE", Some(a), Some(b), None, None) if nodes.is_empty() => {
                    low = [number(a)?; 3];
                    high = [number(b)?; 3];
                }
                ("DOMAIN_MIN" | "DOMAIN_MAX", Some(a), Some(b), Some(c), None)
                    if nodes.is_empty() =>
                {
                    let values = [number(a)?, number(b)?, number(c)?];
                    if tag == "DOMAIN_MIN" {
                        low = values
                    } else {
                        high = values
                    }
                }
                (a, Some(b), Some(c), None, None) if nodes.len() < size.pow(3) => {
                    nodes.push([number(a)?, number(b)?, number(c)?])
                }
                _ => return Err(format!("第 {} 行格式错误或数据过多", line_no + 1)),
            }
        }
        if size == 0 || nodes.len() != size.pow(3) {
            return Err(format!("3D LUT 数据不完整，已读 {} 个节点", nodes.len()));
        }
        for i in 0..3 {
            if low[i] >= high[i] || !(high[i] - low[i]).is_finite() {
                return Err("输入范围必须递增".into());
            }
        }
        Ok(Self {
            size,
            low,
            high,
            nodes,
        })
    }

    fn sample(&self, rgb: Color, strength: f64) -> Color {
        let n = self.size;
        let pos: Color = from_fn(|i| {
            ((rgb[i] - self.low[i]) / (self.high[i] - self.low[i])).clamp(0., 1.) * (n - 1) as f64
        });
        let [r, g, b] = pos.map(|x| (x as usize).min(n - 2));
        let start = r + n * (g + n * b);
        let weights = |x: f64, i: usize| [1. - (x - i as f64), x - i as f64];
        let mut out = [0.; 3];
        for (z, wz) in weights(pos[2], b).into_iter().enumerate() {
            for (y, wy) in weights(pos[1], g).into_iter().enumerate() {
                for (x, wx) in weights(pos[0], r).into_iter().enumerate() {
                    let node = self.nodes[start + x + n * (y + n * z)];
                    for i in 0..3 {
                        out[i] += node[i] * (wx * wy * wz);
                    }
                }
            }
        }
        from_fn(|i| (rgb[i] + (out[i] - rgb[i]) * strength).clamp(0., 1.))
    }
}

fn interp(x: f64, src: &[f64], dst: &[f64]) -> f64 {
    let hi = src.partition_point(|v| *v < x);
    if hi == 0 {
        return dst[0];
    }
    let lo = hi - 1;
    if hi == src.len() {
        return dst[lo];
    }
    if x == src[hi] {
        return dst[hi];
    }
    dst[lo] + (dst[hi] - dst[lo]) / (src[hi] - src[lo]) * (x - src[lo])
}

fn ycc([r, g, b]: Color) -> Color {
    [
        0.299 * r + 0.587 * g + 0.114 * b,
        -0.168736 * r - 0.331264 * g + 0.5 * b,
        0.5 * r - 0.418688 * g - 0.081312 * b,
    ]
}

// Only two adjacent sectors contribute for each chroma component.
fn features([_, cb, cr]: Color) -> [(usize, f64); 4] {
    let hue = (cr.atan2(cb) * (32. / std::f64::consts::TAU)).rem_euclid(32.);
    let a = hue as usize % 32;
    let b = (a + 1) % 32;
    let f = hue.fract();
    [
        (a, cb * (1. - f)),
        (b, cb * f),
        (32 + a, cr * (1. - f)),
        (32 + b, cr * f),
    ]
}

type Matrix = [[f64; 64]; 64];
type Coefficients = [Color; 64];
fn solve(mut matrix: Matrix, mut rhs: Coefficients) -> Coefficients {
    // Cyclic first-difference penalty plus ridge makes the system positive definite.
    for i in 0..64 {
        matrix[i][i] += 0.57;
        for offset in [1, 31] {
            matrix[i][i / 32 * 32 + (i + offset) % 32] -= 0.25;
        }
    }
    for k in 0..64 {
        for i in k + 1..64 {
            let factor = matrix[i][k] / matrix[k][k];
            for j in k + 1..64 {
                matrix[i][j] -= factor * matrix[k][j];
            }
            for c in 0..3 {
                rhs[i][c] -= factor * rhs[k][c];
            }
        }
    }
    for i in (0..64).rev() {
        for c in 0..3 {
            for j in i + 1..64 {
                rhs[i][c] -= matrix[i][j] * rhs[j][c];
            }
            rhs[i][c] /= matrix[i][i];
        }
    }
    rhs.map(|row| row.map(|v| (v * 256.).round_ties_even().clamp(-128., 128.)))
}

fn grid(steps: usize, offset: f64) -> impl Iterator<Item = Color> {
    (0..steps.pow(3)).map(move |i| {
        [i / steps / steps, i / steps % steps, i % steps].map(|v| (v as f64 + offset) / 16.)
    })
}

pub fn convert(text: &str, strength: f64) -> Result<(Vec<u8>, Vec<u8>), String> {
    let cube = Cube::parse(text)?;
    let knots: [f64; 129] = from_fn(|i| (32 * i).min(4095) as f64 / 4095.);
    let neutral = knots.map(|v| cube.sample([v; 3], strength));
    let mut payload = Vec::new();
    let mut curves = [[0.; 129]; 3];
    for c in 0..3 {
        let stage = knots.map(|x| interp(x, &JPEG, &STAGE[c]));
        let delta: [f64; 129] = from_fn(|i| interp(neutral[i][c], &JPEG, &STAGE[c]) - stage[i]);
        let mut last = 0u16;
        for (i, x) in knots.into_iter().enumerate() {
            let value = (x + interp(x, &stage, &delta)).clamp(0., 1.);
            last = last.max((value * 4095.).round_ties_even() as u16);
            payload.extend(last.to_le_bytes());
            curves[c][i] = last as f64 / 4095.;
        }
    }
    let base = |rgb: Color| -> Color {
        from_fn(|c| {
            let x = interp(rgb[c], &JPEG, &STAGE[c]);
            interp(interp(x, &knots, &curves[c]), &STAGE[c], &JPEG)
        })
    };
    let mut matrix = [[0.; 64]; 64];
    let mut rhs = [[0.; 3]; 64];
    for rgb in grid(17, 0.) {
        let source = ycc(base(rgb));
        let target = ycc(cube.sample(rgb, strength));
        let weights = features(source);
        for (i, w) in weights {
            for (j, v) in weights {
                matrix[i][j] += w * v;
            }
            for c in 0..3 {
                rhs[i][c] += w * (target[c] - source[c]);
            }
        }
    }
    let mut coeff = solve(matrix, rhs);
    // Keep chroma correction only if it improves the interleaved validation grid.
    let mut improvement = 0.;
    for rgb in grid(16, 0.5) {
        let original = base(rgb);
        let target = cube.sample(rgb, strength);
        let mut corrected = ycc(original);
        for (i, w) in features(corrected) {
            for c in 0..3 {
                corrected[c] += w * coeff[i][c] / 256.;
            }
        }
        let [y, cb, cr] = corrected;
        let fitted = [
            y - 0.000001218894 * cb + 1.401999589 * cr,
            y - 0.344135678 * cb - 0.714136156 * cr,
            y + 1.772000066 * cb + 0.000000406 * cr,
        ];
        for c in 0..3 {
            improvement +=
                (original[c] - target[c]).powi(2) - (fitted[c].clamp(0., 1.) - target[c]).powi(2);
        }
    }
    if improvement <= 0. {
        coeff.fill([0.; 3]);
    }
    for c in [1, 2, 0] {
        for bank in coeff.chunks_exact(32) {
            let mut row = [0i16; 32];
            for (i, &slot) in SLOTS.iter().enumerate() {
                row[slot] = bank[i][c] as i16;
            }
            for value in row {
                payload.extend(value.to_le_bytes());
            }
        }
    }
    let hash = payload.iter().fold(2166136261u32, |hash, &byte| {
        (hash ^ byte as u32).wrapping_mul(16777619)
    });
    let mut output = b"ISP1".to_vec();
    output.extend(hash.to_le_bytes());
    output.resize(16, 0);
    output.extend(payload);
    let table = jpeg_table(&cube, strength, &output)?;
    Ok((output, table))
}

// Y3D2 addresses every 8-bit (Cr, Cb, Y) triplet. Keep the original
// codes as the baseline so identity also preserves out-of-gamut input.
fn jpeg_table(cube: &Cube, strength: f64, preview: &[u8]) -> Result<Vec<u8>, String> {
    use std::collections::BTreeMap;
    const LIMITS: [usize; 3] = [4096, 16384, 16384];
    let mut dictionaries: [BTreeMap<[u8; 32], usize>; 3] = from_fn(|_| BTreeMap::new());
    let mut blocks = Vec::with_capacity(256 * 256 * 8);
    for cr in -128..128 {
        for cb in -128..128 {
            let (u, v) = (cb as f64, cr as f64);
            let offsets = [
                -0.0000012188941886790896 * u + 1.4019995886573404 * v,
                -0.34413567816533663 * u - 0.7141361555818124 * v,
                1.7720000660738162 * u + 0.00000040629806304661396 * v,
            ];
            for block in 0..8 {
                let mut base = [0u8; 3];
                let mut delta = [[0u8; 32]; 3];
                for i in 0..32 {
                    let y = (block * 32 + i) as f64;
                    let rgb = offsets.map(|x| ((y + x) / 255.).clamp(0., 1.));
                    let mapped = cube.sample(rgb, strength);
                    let change = ycc(from_fn(|c| mapped[c] - rgb[c]));
                    for c in 0..3 {
                        let code = ([y, u, v][c] + 255. * change[c] + [0., 128., 128.][c])
                            .clamp(0., 255.)
                            .round_ties_even() as u8;
                        if i == 0 {
                            base[c] = code;
                        }
                        delta[c][i] = code.wrapping_sub(base[c]);
                    }
                }
                let mut word = u32::from_le_bytes([base[0], base[1], base[2], 0]) as u64;
                for c in 0..3 {
                    let dict = &mut dictionaries[c];
                    let next = dict.len();
                    let index = *dict.entry(delta[c]).or_insert(next);
                    if index >= LIMITS[c] {
                        return Err(format!(
                            "{} 通道超过 {} 种差分，无法无损压缩。请降低强度或更换 LUT。",
                            ["Y", "Cb", "Cr"][c],
                            LIMITS[c]
                        ));
                    }
                    word |= (index as u64) << [24, 36, 50][c];
                }
                blocks.push(word);
            }
        }
    }
    // Canonical pattern order matches the R16 reference encoder.
    let mut remap: [Vec<u64>; 3] = from_fn(|c| vec![0; dictionaries[c].len()]);
    let mut output = vec![0; 16 + blocks.len() * 8];
    for (c, dict) in dictionaries.into_iter().enumerate() {
        let end = output.len() + LIMITS[c] * 32;
        for (rank, (pattern, index)) in dict.into_iter().enumerate() {
            remap[c][index] = rank as u64;
            output.extend(pattern);
        }
        output.resize(end, 0);
    }
    for (dst, word) in output[16..].chunks_exact_mut(8).zip(blocks) {
        let mut packed = word & 0xffffff;
        for (c, shift) in [24, 36, 50].into_iter().enumerate() {
            packed |= remap[c][(word >> shift) as usize & (LIMITS[c] - 1)] << shift;
        }
        dst.copy_from_slice(&packed.to_le_bytes());
    }
    let hash = preview
        .iter()
        .chain(&output[16..])
        .fold(2166136261u32, |h, &b| (h ^ b as u32).wrapping_mul(16777619));
    let len = (output.len() - 16) as u32;
    output[..4].copy_from_slice(b"Y3D2");
    output[4..8].copy_from_slice(&hash.to_le_bytes());
    output[8..12].copy_from_slice(&256u32.to_le_bytes());
    output[12..16].copy_from_slice(&len.to_le_bytes());
    Ok(output)
}

//! Strict three-level RT_RCDATA reader. Never loads or executes the user's PE.
use super::{Error, Result};
use sha2::{Digest, Sha256};
const HIGH: u32 = 0x8000_0000;
/// LSFG 3.1's shaders in a DLL that carries more than them, by `set_digest`. Lossless Scaling 3.3.0.0: ids 1 and
/// 3..98 and the unnamed one (0) are 3.1's bytes; 2 (16-bit output, not used by Retoque) has another storage format.
const KNOWN_3_1_BLOCKS: &[&str] = &["383aa9f51228f0422d10bfdadd35e526db77bf8f6dd46c07a49f4a601dc68ba9"];
/// Ids 101..133, LSFG 4, in the same release.
const KNOWN_4_BLOCKS: &[&str] = &["d460d6f1a1f2b953b9502dfa298fe6a2d59f19d2a71582621f746e865f83534e"];
fn invalid() -> Error {
    Error::Failed("Invalid or unsupported LSFG PE resources".into())
}
/// The PE is sound but its shader set is not 3.1's: another Lossless Scaling release, not a damaged file.
fn other_version() -> Error {
    Error::UnsupportedVersion
}
fn bytes(b: &[u8], p: usize, n: usize) -> Result<&[u8]> {
    b.get(p..p.checked_add(n).ok_or_else(invalid)?).ok_or_else(invalid)
}
fn u16_at(b: &[u8], p: usize) -> Result<u16> {
    Ok(u16::from_le_bytes(bytes(b, p, 2)?.try_into().unwrap()))
}
fn u32_at(b: &[u8], p: usize) -> Result<u32> {
    Ok(u32::from_le_bytes(bytes(b, p, 4)?.try_into().unwrap()))
}
fn entries(b: &[u8], p: usize) -> Result<Vec<(u32, u32)>> {
    bytes(b, p, 16)?;
    let n = usize::from(u16_at(b, p + 12)?) + usize::from(u16_at(b, p + 14)?);
    if n > 256 {
        return Err(invalid());
    }
    (0..n)
        .map(|i| Ok((u32_at(b, p + 16 + i * 8)?, u32_at(b, p + 20 + i * 8)?)))
        .collect()
}
fn directory(p: u32) -> Result<usize> {
    if p & HIGH == 0 {
        return Err(invalid());
    }
    Ok((p & !HIGH) as usize)
}
/// SHA-256 over each module in id order, its byte length (u32 LE) first.
fn set_digest(modules: &[Vec<u32>]) -> String {
    let mut hash = Sha256::new();
    for module in modules {
        hash.update((module.len() as u32 * 4).to_le_bytes());
        for word in module {
            hash.update(word.to_le_bytes());
        }
    }
    format!("{:x}", hash.finalize())
}
/// Exactly ids 0..98, or a larger set whose 0..98 are a known 3.1 block; bounded names, section mappings, language variants and SPIR-V instructions. A sound PE with
/// another shader set is `UnsupportedVersion`, so callers can offer the pinned 3.1 package instead of a failure.
pub fn extract(b: &[u8]) -> Result<Vec<Vec<u32>>> {
    extract_with(b, KNOWN_3_1_BLOCKS)
}
/// LSFG 4's 33 shaders, or `None` when this DLL has none that Retoque knows.
pub fn extract_lsfg4(b: &[u8]) -> Result<Option<Vec<Vec<u32>>>> {
    extract_lsfg4_with(b, KNOWN_4_BLOCKS)
}
fn extract_lsfg4_with(b: &[u8], known: &[&str]) -> Result<Option<Vec<Vec<u32>>>> {
    let (_, modules) = read(b, 101..134)?;
    Ok(modules.filter(|m| known.contains(&set_digest(m).as_str())))
}
fn extract_with(b: &[u8], known: &[&str]) -> Result<Vec<Vec<u32>>> {
    let (larger, modules) = read(b, 0..99)?;
    if !larger {
        return modules.ok_or_else(invalid);
    }
    // Ids and even interfaces can stay while the shaders change, so only the exact set runs as 3.1.
    modules
        .filter(|m| known.contains(&set_digest(m).as_str()))
        .ok_or_else(other_version)
}
/// Whether the DLL holds more than 99 shaders, and the ones in `ids` when all of them are there.
fn read(b: &[u8], ids: std::ops::Range<u32>) -> Result<(bool, Option<Vec<Vec<u32>>>)> {
    if bytes(b, 0, 2)? != b"MZ" || b.len() > super::MAX_DLL {
        return Err(invalid());
    }
    let pe = u32_at(b, 60)? as usize;
    if pe > 16 * 1024 * 1024 || bytes(b, pe, 4)? != b"PE\0\0" {
        return Err(invalid());
    }
    let n = usize::from(u16_at(b, pe + 6)?);
    if !(1..=96).contains(&n) {
        return Err(invalid());
    }
    let olen = usize::from(u16_at(b, pe + 20)?);
    if olen > 4096 {
        return Err(invalid());
    }
    let opt = bytes(b, pe + 24, olen)?;
    let d = match u16_at(opt, 0)? {
        0x10b => 96,
        0x20b => 112,
        _ => return Err(invalid()),
    };
    if u32_at(opt, d - 4)? < 3 {
        return Err(invalid());
    }
    let rva = u32_at(opt, d + 16)?;
    let size = u32_at(opt, d + 20)?;
    if rva == 0 || !(16..=64 * 1024 * 1024).contains(&size) {
        return Err(invalid());
    }
    let table = bytes(b, pe + 24 + olen, n * 40)?;
    let mut resource = None;
    for s in table.as_chunks::<40>().0 {
        let va = u32_at(s, 12)?;
        if let Some(delta) = rva.checked_sub(va)
            && delta
                .checked_add(size)
                .is_some_and(|end| end <= u32_at(s, 16).unwrap_or(0))
        {
            if resource.is_some() {
                return Err(invalid());
            }
            let start = (u32_at(s, 20)? as usize)
                .checked_add(delta as usize)
                .ok_or_else(invalid)?;
            resource = Some(bytes(b, start, size as usize)?);
        }
    }
    let r = resource.ok_or_else(invalid)?;
    let roots: Vec<_> = entries(r, 0)?.into_iter().filter(|(id, _)| *id == 10).collect();
    if roots.len() != 1 {
        return Err(invalid());
    }
    let shaders = entries(r, directory(roots[0].1)?)?;
    if shaders.len() < 99 {
        return Err(other_version());
    }
    let larger = shaders.len() > 99;
    let mut result = vec![None; ids.len()];
    for (name, langs) in shaders {
        let id = if name & HIGH != 0 {
            let p = (name & !HIGH) as usize;
            let len = usize::from(u16_at(r, p)?);
            // 3.3 names id 0 with an empty string.
            if len > 3 || (len == 0 && !larger) {
                return Err(other_version());
            }
            let mut id = 0u32;
            for chunk in bytes(r, p + 2, len * 2)?.as_chunks::<2>().0 {
                let c = u16::from_le_bytes(*chunk);
                if !(48..=57).contains(&c) {
                    return Err(other_version());
                }
                id = id * 10 + u32::from(c - 48);
            }
            id
        } else {
            name
        };
        if !larger && id >= 99 {
            return Err(other_version());
        }
        if !ids.contains(&id) {
            continue;
        }
        let slot = &mut result[(id - ids.start) as usize];
        if slot.is_some() {
            return Err(invalid());
        }
        let languages = entries(r, directory(langs)?)?;
        if languages.is_empty() || languages.len() > 16 {
            return Err(invalid());
        }
        let mut module: Option<Vec<u32>> = None;
        for (_, leaf) in languages {
            if leaf & HIGH != 0 {
                return Err(invalid());
            }
            let p = leaf as usize;
            bytes(r, p, 16)?;
            let off = u32_at(r, p)?.checked_sub(rva).ok_or_else(invalid)? as usize;
            let len = u32_at(r, p + 4)? as usize;
            if !(20..=4 * 1024 * 1024).contains(&len) || !len.is_multiple_of(4) {
                return Err(invalid());
            }
            let words: Vec<u32> = bytes(r, off, len)?
                .as_chunks::<4>()
                .0
                .iter()
                .map(|c| u32::from_le_bytes(*c))
                .collect();
            if words[0] != 0x07230203 || words[3] > 1_000_000 || words[4] != 0 {
                return Err(invalid());
            }
            let mut at = 5;
            while at < words.len() {
                let count = (words[at] >> 16) as usize;
                if count == 0 || count > words.len() - at {
                    return Err(invalid());
                }
                at += count;
            }
            if module.as_ref().is_some_and(|m| m != &words) {
                return Err(invalid());
            }
            module = Some(words);
        }
        *slot = module;
    }
    Ok((larger, result.into_iter().collect()))
}

#[cfg(test)]
mod tests {
    use super::*;
    fn put(b: &mut [u8], p: usize, v: u32) {
        b[p..p + 4].copy_from_slice(&v.to_le_bytes());
    }
    fn fixture() -> Vec<u8> {
        fixture_of(99)
    }
    /// Entries 0..count; the ones past 98 reuse entry 98's language directory.
    fn fixture_of(count: usize) -> Vec<u8> {
        let mut b = vec![0; 512 + 8192];
        b[..2].copy_from_slice(b"MZ");
        put(&mut b, 60, 64);
        b[64..68].copy_from_slice(b"PE\0\0");
        b[70] = 1;
        b[84] = 240;
        b[88..90].copy_from_slice(&0x20bu16.to_le_bytes());
        put(&mut b, 196, 16);
        put(&mut b, 216, 0x1000);
        put(&mut b, 220, 8192);
        put(&mut b, 340, 0x1000);
        put(&mut b, 344, 8192);
        put(&mut b, 348, 512);
        let r = &mut b[512..];
        r[14] = 1;
        put(r, 16, 10);
        put(r, 20, HIGH | 32);
        r[46] = count as u8;
        for id in 99..count {
            put(r, 48 + id * 8, id as u32 + 2);
            put(r, 52 + id * 8, HIGH | (1024 + 98 * 32) as u32);
        }
        for id in 0..99usize {
            put(r, 48 + id * 8, id as u32);
            put(r, 52 + id * 8, HIGH | (1024 + id * 32) as u32);
            let lang = 1024 + id * 32;
            r[lang + 14] = 1;
            put(r, lang + 16, 1033);
            put(r, lang + 20, (4200 + id * 16) as u32);
            put(r, 4200 + id * 16, (0x1000 + 6000 + id * 20) as u32);
            put(r, 4204 + id * 16, 20);
            put(r, 6000 + id * 20, 0x07230203);
            put(r, 6004 + id * 20, 0x10000);
            put(r, 6012 + id * 20, 1);
        }
        b
    }
    #[test]
    fn all_ids_and_truncated_inputs() {
        let b = fixture();
        assert_eq!(extract(&b).unwrap().len(), 99);
        for n in [0, 64, 88, 200, 512, 1000, b.len() - 1] {
            assert!(extract(&b[..n]).is_err());
        }
    }
    #[test]
    fn rejects_duplicates_cycles_out_of_range_and_conflicting_language() {
        for (at, value) in [
            (512 + 56, 0),
            (512 + 20, HIGH),
            (512 + 52, 0),
            (512 + 4204, u32::MAX),
            (512 + 4200, 0xfffffff0),
        ] {
            let mut b = fixture();
            put(&mut b, at, value);
            assert!(extract(&b).is_err(), "{at}");
        }
    }
    #[test]
    fn another_shader_set_is_an_unsupported_version_not_a_damaged_file() {
        let mut high = fixture();
        put(&mut high, 512 + 48, 99);
        assert_eq!(extract(&high), Err(Error::UnsupportedVersion));
        let mut duplicate = fixture();
        put(&mut duplicate, 512 + 56, 0);
        assert!(matches!(extract(&duplicate), Err(Error::Failed(_))));
    }
    #[test]
    fn a_larger_set_is_3_1_only_with_the_exact_known_block() {
        let plain = extract(&fixture()).unwrap();
        let digest = set_digest(&plain);
        let known = [digest.as_str()];
        // As 3.3: ids 0..98 and more after a gap, id 0 under an empty name.
        let mut larger = fixture_of(120);
        put(&mut larger, 512 + 48, HIGH | 8188);
        assert_eq!(extract_with(&larger, &known).unwrap(), plain);
        assert_eq!(extract(&larger), Err(Error::UnsupportedVersion));
        // One changed shader, one missing and one doubled.
        let mut changed = larger.clone();
        put(&mut changed, 512 + 6000 + 40 * 20 + 8, 7);
        assert_eq!(extract_with(&changed, &known), Err(Error::UnsupportedVersion));
        let mut missing = larger.clone();
        put(&mut missing, 512 + 48 + 40 * 8, 200);
        assert_eq!(extract_with(&missing, &known), Err(Error::UnsupportedVersion));
        let mut doubled = larger.clone();
        put(&mut doubled, 512 + 48 + 40 * 8, 41);
        assert!(matches!(extract_with(&doubled, &known), Err(Error::Failed(_))));
        // An empty name means id 0 only there.
        let mut unnamed = fixture();
        put(&mut unnamed, 512 + 48, HIGH | 8188);
        assert_eq!(extract_with(&unnamed, &known), Err(Error::UnsupportedVersion));
    }
    #[test]
    fn lsfg4_needs_all_33_known_shaders() {
        assert_eq!(extract_lsfg4(&fixture()), Ok(None));
        // The last 33 of 100 entries take ids 101..133.
        let mut whole = fixture_of(100);
        for entry in 67..100 {
            put(&mut whole, 512 + 48 + entry * 8, entry as u32 + 34);
        }
        let modules = read(&whole, 101..134).unwrap().1.unwrap();
        assert_eq!(modules.len(), 33);
        let digest = set_digest(&modules);
        assert_eq!(extract_lsfg4_with(&whole, &[&digest]).unwrap(), Some(modules));
        assert_eq!(extract_lsfg4(&whole), Ok(None));
        put(&mut whole, 512 + 48 + 99 * 8, 134);
        assert_eq!(extract_lsfg4_with(&whole, &[&digest]), Ok(None));
    }
    #[test]
    fn a_module_boundary_is_part_of_the_digest() {
        assert_ne!(set_digest(&[vec![1, 2], vec![3]]), set_digest(&[vec![1], vec![2, 3]]));
    }
}

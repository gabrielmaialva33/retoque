//! LSFG 4, ids 101..133 of Lossless Scaling 3.3's lsfg-vk.dll, converted like 3.1's into the `lsfg4` folder of the same
//! cache directory, where the game's one ShaderDir finds both.
use super::{Error, Result};
use super::{Lsfg4, Progress, Set, check_cancel, cross, dxc, pe, publish_set, verified_set};
use std::{
    path::{Path, PathBuf},
    sync::atomic::AtomicBool,
};
const SET: Set = Set {
    pipeline: "lsfg4-r16f-sm60-cross-0.7.2-sys-aa217ae-dxc-1.8.2505.1-v1",
    first: 101,
    count: 33,
};
pub(super) fn state(cache: &Path, hash: &str) -> Lsfg4 {
    if verified_set(&cache.join("lsfg4"), hash, &SET) {
        Lsfg4::Ready
    } else {
        Lsfg4::Absent
    }
}
/// Only a cancellation is an error: whatever else stops LSFG 4 leaves the 3.1 cache it belongs to usable.
pub(super) fn ensure(
    cache: &Path,
    hash: &str,
    dll: &[u8],
    cancel: &AtomicBool,
    progress: &mut dyn FnMut(Progress),
    compiler: &dyn Fn() -> Option<PathBuf>,
) -> Result<Lsfg4> {
    if state(cache, hash) == Lsfg4::Ready {
        return Ok(Lsfg4::Ready);
    }
    let result = (|| {
        let Some(mut modules) = pe::extract_lsfg4(dll)? else {
            return Ok(Lsfg4::Absent);
        };
        modules.iter_mut().for_each(|m| float_weights(m));
        let Some(compiler) = compiler() else {
            return Ok(Lsfg4::Absent);
        };
        let compiler = dxc::Dxc::load(&compiler)?;
        let root = cache
            .parent()
            .ok_or_else(|| Error::Failed("Shader cache has no parent".into()))?;
        publish_set(
            root,
            &cache.join("lsfg4"),
            hash,
            &SET,
            &modules,
            cancel,
            progress,
            &mut |module| {
                let (hlsl, bindings) = cross::hlsl(module)?;
                Ok((compiler.compile(&hlsl)?, bindings))
            },
        )?;
        Ok(Lsfg4::Ready)
    })();
    check_cancel(cancel)?;
    match result {
        Err(Error::Cancelled) => Err(Error::Cancelled),
        Err(e) => Ok(Lsfg4::Failed(e.to_string())),
        ok => ok,
    }
}
/// 102 and 127 declare R16 outputs, which would clamp to 0..1 the weights 103 puts through exp(): make them R16F.
fn float_weights(words: &mut [u32]) {
    const OP_TYPE_IMAGE: u32 = 25;
    const R16F: u32 = 9;
    const R16: u32 = 14;
    let mut at = 5;
    while at < words.len() {
        // The format is the instruction's ninth word; pe.rs checked that no count is zero or runs past the end.
        let count = (words[at] >> 16) as usize;
        if words[at] & 0xffff == OP_TYPE_IMAGE && count >= 9 && words[at + 8] == R16 {
            words[at + 8] = R16F;
        }
        at += count.max(1);
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;
    #[test]
    fn only_r16_storage_images_become_float() {
        let image = |format| [9 << 16 | 25, 2, 3, 1, 0, 1, 0, 2, format];
        let mut words = vec![0x0723_0203, 0x10000, 0, 9, 0];
        words.extend(image(14));
        words.extend([2 << 16 | 14, 14]);
        words.extend(image(4));
        let mut expected = words.clone();
        expected[5 + 8] = 9;
        float_weights(&mut words);
        assert_eq!(words, expected);
    }
    #[test]
    fn its_folder_belongs_to_one_dll_and_never_decides_3_1() {
        let temp = tempfile::tempdir().unwrap();
        let cache = temp.path().join("hash");
        fs::create_dir(&cache).unwrap();
        let cancel = AtomicBool::new(false);
        let bytes = b"DXBC synthetic shader container padding".to_vec();
        publish_set(
            temp.path(),
            &cache.join("lsfg4"),
            "hash",
            &SET,
            &vec![vec![0]; 33],
            &cancel,
            &mut |_| {},
            &mut |_| Ok((bytes.clone(), Default::default())),
        )
        .unwrap();
        assert!(cache.join("lsfg4/101.cso").is_file() && cache.join("lsfg4/133.cso").is_file());
        assert_eq!(state(&cache, "hash"), Lsfg4::Ready);
        assert_eq!(state(&cache, "other"), Lsfg4::Absent);
        fs::write(cache.join("lsfg4/133.cso"), b"DXBC damaged").unwrap();
        assert_eq!(state(&cache, "hash"), Lsfg4::Absent);
        // An unreadable DLL costs LSFG 4 only; a cancellation is still one.
        let none = || None;
        let failed = ensure(&cache, "hash", b"not a DLL", &cancel, &mut |_| {}, &none).unwrap();
        assert!(matches!(failed, Lsfg4::Failed(_)));
        cancel.store(true, std::sync::atomic::Ordering::Relaxed);
        assert_eq!(
            ensure(&cache, "hash", b"not a DLL", &cancel, &mut |_| {}, &none),
            Err(Error::Cancelled)
        );
    }
}

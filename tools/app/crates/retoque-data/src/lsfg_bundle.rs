//! Ready LSFG package from Retoque's separate component mirror. The archive and every installed file are pinned;
//! no game folder is touched and enabling LSFG still requires the ordinary reviewed settings plan.
use crate::lsfg_prepare::{self, PreparedCache};
use sha2::{Digest, Sha256};
use std::{
    collections::{BTreeMap, HashSet},
    fs,
    io::{Cursor, Read, Write},
    path::{Path, PathBuf},
    sync::atomic::AtomicBool,
};

pub const TAG: &str = "lsfg-3.1-d22b2d3f";
pub const ASSET: &str = "lsfg-3.1-d22b2d3f-x64.zip";
pub const DLL_SHA256: &str = "d22b2d3f77b31fb7926a08dec2a118c6e83ba6e772fe0f16476abf986c865804";
pub const PACKAGE_SHA256: &str = "78b3e378561d7c60e83f4a2ed29890bd068ee0bb8b43be98ce5e4c0aabce8293";
pub const PACKAGE_SIZE: u64 = 1_814_561;
pub const MAX_DOWNLOAD: u64 = 16 * 1024 * 1024;
const MAX_UNPACKED: u64 = 16 * 1024 * 1024;
const MAX_DLL: usize = 128 * 1024 * 1024;
const MAX_SHADER: u64 = 4 * 1024 * 1024;
const MAX_JSON: u64 = 1024 * 1024;
const PACKAGE_ENTRIES: usize = 102;

pub fn asset_url() -> String {
    crate::mirror::asset_url(TAG, ASSET)
}

pub fn source_dir(data: &Path) -> PathBuf {
    data.join("lsfg-packages").join(DLL_SHA256)
}

fn cache_dir(data: &Path, hash: &str) -> PathBuf {
    data.join("lsfg-cache").join(hash)
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Downloaded {
    pub source: PathBuf,
    pub cache: PreparedCache,
}

#[derive(Clone, Copy)]
struct Pins<'a> {
    package_size: u64,
    package_sha256: &'a str,
    dll_sha256: &'a str,
}

const PINS: Pins<'_> = Pins {
    package_size: PACKAGE_SIZE,
    package_sha256: PACKAGE_SHA256,
    dll_sha256: DLL_SHA256,
};

fn failed(message: impl Into<String>) -> lsfg_prepare::Error {
    lsfg_prepare::Error::Failed(message.into())
}

fn sha256(bytes: &[u8]) -> String {
    format!("{:x}", Sha256::digest(bytes))
}

pub trait Fetcher {
    fn get(&self, url: &str, cancel: &AtomicBool, progress: &mut dyn FnMut(u64)) -> lsfg_prepare::Result<Vec<u8>>;
}

pub struct MirrorFetcher;
impl Fetcher for MirrorFetcher {
    fn get(&self, url: &str, cancel: &AtomicBool, progress: &mut dyn FnMut(u64)) -> lsfg_prepare::Result<Vec<u8>> {
        let expected = asset_url();
        if url != expected {
            return Err(failed("LSFG package URL is not pinned"));
        }
        crate::fetch::get_cancellable(url, MAX_DOWNLOAD, progress, cancel, |next, redirect| {
            if redirect {
                crate::mirror::allowed_redirect(next)
            } else {
                next == expected
            }
        })
        .map_err(|e| {
            if cancel.load(std::sync::atomic::Ordering::Relaxed) {
                lsfg_prepare::Error::Cancelled
            } else {
                lsfg_prepare::Error::from(e)
            }
        })
    }
}

fn valid_layout(path: &Path) -> bool {
    let Ok(bytes) = lsfg_prepare::read_bounded(path, MAX_JSON as usize) else {
        return false;
    };
    let Ok(layout) = serde_json::from_slice::<BTreeMap<String, BTreeMap<u32, String>>>(&bytes) else {
        return false;
    };
    layout.len() == 99
        && (0..99).all(|rid| layout.contains_key(&rid.to_string()))
        && layout
            .values()
            .flatten()
            .all(|(_, kind)| matches!(kind.as_str(), "b" | "s" | "t" | "u"))
}

fn valid_dll(path: &Path, hash: &str) -> bool {
    lsfg_prepare::read_bounded(path, MAX_DLL).is_ok_and(|bytes| {
        sha256(&bytes) == hash
            && retoque_core::pe_version::read_header(&mut Cursor::new(&bytes))
                .is_some_and(|h| h.machine == retoque_core::pe_version::Machine::X64 && h.dll)
    })
}

fn installed_with_pins(data: &Path, pins: Pins<'_>) -> lsfg_prepare::Result<Option<Downloaded>> {
    let source = data.join("lsfg-packages").join(pins.dll_sha256);
    if !source.join("lsfg-vk.dll").try_exists()? {
        return Ok(None);
    }
    let Some(cache) = lsfg_prepare::prepared_cache(&source, data)? else {
        return Err(failed("Installed LSFG package failed verification"));
    };
    if cache.dll_sha256 != pins.dll_sha256
        || cache.directory != cache_dir(data, pins.dll_sha256)
        || !valid_dll(&source.join("lsfg-vk.dll"), pins.dll_sha256)
        || !valid_layout(&cache.directory.join("layout.json"))
    {
        return Err(failed("Installed LSFG package failed verification"));
    }
    Ok(Some(Downloaded { source, cache }))
}

pub fn installed(data: &Path) -> lsfg_prepare::Result<Option<Downloaded>> {
    installed_with_pins(data, PINS)
}

fn expected_names() -> HashSet<String> {
    let mut names: HashSet<String> = (0..99).map(|rid| format!("cache/{rid}.cso")).collect();
    names.extend([
        "cache/manifest.json".into(),
        "cache/layout.json".into(),
        "source/lsfg-vk.dll".into(),
    ]);
    names
}

fn write_entry(reader: &mut dyn Read, size: u64, output: &Path, cancel: &AtomicBool) -> lsfg_prepare::Result<()> {
    let mut file = fs::OpenOptions::new().write(true).create_new(true).open(output)?;
    let mut remaining = size;
    let mut buffer = [0u8; 65536];
    while remaining > 0 {
        lsfg_prepare::check_cancel(cancel)?;
        let chunk = remaining.min(buffer.len() as u64) as usize;
        let count = reader.read(&mut buffer[..chunk])?;
        if count == 0 {
            return Err(failed("Truncated LSFG package member"));
        }
        file.write_all(&buffer[..count])?;
        remaining -= count as u64;
    }
    file.sync_all()?;
    Ok(())
}

fn unpack(bytes: &[u8], destination: &Path, cancel: &AtomicBool) -> lsfg_prepare::Result<()> {
    let mut zip = zip::ZipArchive::new(Cursor::new(bytes)).map_err(|e| failed(e.to_string()))?;
    let mut expected = expected_names();
    if zip.len() != PACKAGE_ENTRIES {
        return Err(failed("LSFG package has an invalid member count"));
    }
    fs::create_dir(destination.join("cache"))?;
    fs::create_dir(destination.join("source"))?;
    let mut total = 0u64;
    for index in 0..zip.len() {
        lsfg_prepare::check_cancel(cancel)?;
        let mut entry = zip.by_index(index).map_err(|e| failed(e.to_string()))?;
        let name = entry.name().to_owned();
        let kind = entry.unix_mode().unwrap_or(0) & 0o170000;
        if !expected.remove(&name) || !entry.is_file() || entry.encrypted() || !matches!(kind, 0 | 0o100000) {
            return Err(failed("LSFG package member is outside the allowlist"));
        }
        let limit = if name == "source/lsfg-vk.dll" {
            MAX_DLL as u64
        } else if name.ends_with(".cso") {
            MAX_SHADER
        } else {
            MAX_JSON
        };
        if entry.size() == 0 || entry.size() > limit {
            return Err(failed("LSFG package member has an invalid size"));
        }
        total = total
            .checked_add(entry.size())
            .filter(|total| *total <= MAX_UNPACKED)
            .ok_or_else(|| failed("LSFG package exceeds its unpacked size limit"))?;
        let size = entry.size();
        write_entry(&mut entry, size, &destination.join(name), cancel)?;
    }
    if !expected.is_empty() {
        return Err(failed("LSFG package is incomplete"));
    }
    Ok(())
}

fn publish(directory: &Path, destination: &Path, valid: impl Fn(&Path) -> bool) -> lsfg_prepare::Result<()> {
    if destination.exists() {
        return if valid(destination) {
            Ok(())
        } else {
            Err(failed("LSFG destination already exists but is incomplete"))
        };
    }
    if let Some(parent) = destination.parent() {
        fs::create_dir_all(parent)?;
    }
    match fs::rename(directory, destination) {
        Ok(()) => Ok(()),
        Err(_) if valid(destination) => Ok(()),
        Err(error) => Err(lsfg_prepare::Error::from(error)),
    }
}

fn install_archive(data: &Path, bytes: &[u8], pins: Pins<'_>, cancel: &AtomicBool) -> lsfg_prepare::Result<Downloaded> {
    if !data.is_absolute() {
        return Err(failed("App data path must be absolute"));
    }
    if bytes.len() as u64 != pins.package_size || bytes.len() as u64 > MAX_DOWNLOAD {
        return Err(failed("LSFG package size mismatch"));
    }
    if sha256(bytes) != pins.package_sha256 {
        return Err(failed("LSFG package SHA-256 mismatch"));
    }
    fs::create_dir_all(data)?;
    let staging = tempfile::Builder::new().prefix(".download-").tempdir_in(data)?;
    unpack(bytes, staging.path(), cancel)?;
    let staged_cache = staging.path().join("cache");
    let staged_source = staging.path().join("source");
    if !valid_dll(&staged_source.join("lsfg-vk.dll"), pins.dll_sha256)
        || !lsfg_prepare::verified_cache(&staged_cache, pins.dll_sha256)
        || !valid_layout(&staged_cache.join("layout.json"))
    {
        return Err(failed("LSFG package content failed verification"));
    }
    lsfg_prepare::check_cancel(cancel)?;
    publish(&staged_cache, &cache_dir(data, pins.dll_sha256), |path| {
        lsfg_prepare::verified_cache(path, pins.dll_sha256) && valid_layout(&path.join("layout.json"))
    })?;
    publish(
        &staged_source,
        &data.join("lsfg-packages").join(pins.dll_sha256),
        |path| valid_dll(&path.join("lsfg-vk.dll"), pins.dll_sha256),
    )?;
    lsfg_prepare::check_cancel(cancel)?;
    installed_with_pins(data, pins)?.ok_or_else(|| failed("LSFG package disappeared after installation"))
}

pub fn download(
    data: &Path,
    consent: bool,
    fetcher: &dyn Fetcher,
    cancel: &AtomicBool,
    progress: &mut dyn FnMut(u64),
) -> lsfg_prepare::Result<Downloaded> {
    download_with_pins(data, consent, fetcher, cancel, progress, PINS)
}

fn download_with_pins(
    data: &Path,
    consent: bool,
    fetcher: &dyn Fetcher,
    cancel: &AtomicBool,
    progress: &mut dyn FnMut(u64),
    pins: Pins<'_>,
) -> lsfg_prepare::Result<Downloaded> {
    if !consent {
        return Err(failed("LSFG package download requires confirmation"));
    }
    lsfg_prepare::check_cancel(cancel)?;
    if let Some(installed) = installed_with_pins(data, pins)? {
        return Ok(installed);
    }
    let bytes = fetcher.get(&asset_url(), cancel, progress)?;
    lsfg_prepare::check_cancel(cancel)?;
    install_archive(data, &bytes, pins, cancel)
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;
    use std::sync::atomic::Ordering;

    fn dll() -> Vec<u8> {
        let mut bytes = vec![0u8; 90];
        bytes[..2].copy_from_slice(b"MZ");
        bytes[60..64].copy_from_slice(&64u32.to_le_bytes());
        bytes[64..68].copy_from_slice(b"PE\0\0");
        bytes[68..70].copy_from_slice(&0x8664u16.to_le_bytes());
        bytes[84..86].copy_from_slice(&2u16.to_le_bytes());
        bytes[86..88].copy_from_slice(&0x2000u16.to_le_bytes());
        bytes[88..90].copy_from_slice(&0x20bu16.to_le_bytes());
        bytes
    }

    struct SyntheticPackage {
        bytes: Vec<u8>,
        sha256: String,
        dll_sha256: String,
    }

    impl SyntheticPackage {
        fn pins(&self) -> Pins<'_> {
            Pins {
                package_size: self.bytes.len() as u64,
                package_sha256: &self.sha256,
                dll_sha256: &self.dll_sha256,
            }
        }
    }

    fn archive(entries: &BTreeMap<String, Vec<u8>>) -> Vec<u8> {
        let mut bytes = Cursor::new(Vec::new());
        {
            let mut zip = zip::ZipWriter::new(&mut bytes);
            for (name, content) in entries {
                zip.start_file(name, zip::write::SimpleFileOptions::default()).unwrap();
                zip.write_all(content).unwrap();
            }
            zip.finish().unwrap();
        }
        bytes.into_inner()
    }

    fn synthetic() -> SyntheticPackage {
        let dll = dll();
        let dll_sha256 = sha256(&dll);
        let shader = b"DXBC synthetic shader container padding".to_vec();
        let shader_sha256 = sha256(&shader);
        let mut entries = BTreeMap::new();
        for rid in 0..99 {
            entries.insert(format!("cache/{rid}.cso"), shader.clone());
        }
        entries.insert(
            "cache/manifest.json".into(),
            serde_json::to_vec(&json!({
                "pipeline": lsfg_prepare::PIPELINE,
                "dll_sha256": dll_sha256,
                "shaders": vec![shader_sha256; 99],
            }))
            .unwrap(),
        );
        let layout: BTreeMap<String, BTreeMap<u32, String>> =
            (0..99).map(|rid| (rid.to_string(), BTreeMap::new())).collect();
        entries.insert("cache/layout.json".into(), serde_json::to_vec(&layout).unwrap());
        entries.insert("source/lsfg-vk.dll".into(), dll);
        let bytes = archive(&entries);
        let sha256 = sha256(&bytes);
        SyntheticPackage {
            bytes,
            sha256,
            dll_sha256,
        }
    }

    struct StaticFetcher {
        package: SyntheticPackage,
    }

    impl Fetcher for StaticFetcher {
        fn get(&self, url: &str, _: &AtomicBool, progress: &mut dyn FnMut(u64)) -> lsfg_prepare::Result<Vec<u8>> {
            assert_eq!(url, asset_url());
            progress(self.package.bytes.len() as u64);
            Ok(self.package.bytes.clone())
        }
    }

    #[test]
    #[ignore = "local authorized LSFG package supplied explicitly; no network or redistribution in tests"]
    fn local_release_package_passes_production_pins_and_install() {
        let path = std::env::var_os("RETOQUE_LSFG_PACKAGE").expect("set RETOQUE_LSFG_PACKAGE to the staged ZIP");
        let bytes = fs::read(path).unwrap();
        let temp = tempfile::tempdir().unwrap();
        let cancel = AtomicBool::new(false);
        let ready = install_archive(temp.path(), &bytes, PINS, &cancel).unwrap();
        assert_eq!(ready.cache.dll_sha256, DLL_SHA256);
        assert!(installed(temp.path()).unwrap().is_some());
        assert!((0..99).all(|rid| ready.cache.directory.join(format!("{rid}.cso")).is_file()));
    }

    #[test]
    fn production_url_is_the_pinned_mirror_asset_and_other_urls_are_refused() {
        assert_eq!(
            asset_url(),
            "https://github.com/gabrielmaialva33/retoque-components/releases/download/lsfg-3.1-d22b2d3f/lsfg-3.1-d22b2d3f-x64.zip"
        );
        assert!(crate::mirror::allowed_asset_url(&asset_url()));
        let error = MirrorFetcher
            .get("https://example.invalid/lsfg.zip", &AtomicBool::new(false), &mut |_| {})
            .unwrap_err();
        assert!(error.to_string().contains("not pinned"));
    }

    #[test]
    fn consent_digest_and_complete_verified_install_are_required() {
        let temp = tempfile::tempdir().unwrap();
        let package = synthetic();
        let fetcher = StaticFetcher { package };
        let cancel = AtomicBool::new(false);
        let pins = fetcher.package.pins();
        let error = download_with_pins(temp.path(), false, &fetcher, &cancel, &mut |_| {}, pins).unwrap_err();
        assert!(error.to_string().contains("requires confirmation"));
        assert!(!temp.path().join("lsfg-cache").exists());

        let ready = download_with_pins(temp.path(), true, &fetcher, &cancel, &mut |_| {}, pins).unwrap();
        assert_eq!(ready.cache.dll_sha256, fetcher.package.dll_sha256);
        assert_eq!(
            ready.source,
            temp.path().join("lsfg-packages").join(&fetcher.package.dll_sha256)
        );
        assert!((0..99).all(|rid| ready.cache.directory.join(format!("{rid}.cso")).is_file()));
        assert!(
            installed_with_pins(temp.path(), fetcher.package.pins())
                .unwrap()
                .is_some()
        );

        let reused = lsfg_prepare::ensure_lsfg_shaders(
            &ready.source,
            temp.path(),
            &temp.path().join("no-compiler"),
            false,
            &cancel,
            &mut |_| {},
        )
        .unwrap();
        assert_eq!(reused.directory, ready.cache.directory);
        assert_eq!(reused.dll_sha256, ready.cache.dll_sha256);
    }

    #[test]
    fn altered_or_unlisted_archives_leave_no_published_files() {
        let temp = tempfile::tempdir().unwrap();
        let package = synthetic();
        let cancel = AtomicBool::new(false);
        let mut altered = package.bytes.clone();
        altered[0] ^= 1;
        assert!(install_archive(temp.path(), &altered, package.pins(), &cancel).is_err());

        let mut entries = BTreeMap::new();
        entries.insert("../escape".into(), b"bad".to_vec());
        let bytes = archive(&entries);
        let archive_sha256 = sha256(&bytes);
        let pins = Pins {
            package_size: bytes.len() as u64,
            package_sha256: &archive_sha256,
            dll_sha256: &package.dll_sha256,
        };
        assert!(install_archive(temp.path(), &bytes, pins, &cancel).is_err());
        assert!(!temp.path().join("escape").exists());
        assert!(!temp.path().join("lsfg-cache").exists());
        assert!(!temp.path().join("lsfg-packages").exists());
    }

    #[test]
    fn an_existing_cache_is_reused_and_cancellation_publishes_nothing_new() {
        let temp = tempfile::tempdir().unwrap();
        let package = synthetic();
        let cancel = AtomicBool::new(false);
        let ready = install_archive(temp.path(), &package.bytes, package.pins(), &cancel).unwrap();
        fs::remove_dir_all(&ready.source).unwrap();
        let restored = install_archive(temp.path(), &package.bytes, package.pins(), &cancel).unwrap();
        assert_eq!(restored, ready);

        let other = tempfile::tempdir().unwrap();
        cancel.store(true, Ordering::Relaxed);
        assert_eq!(
            install_archive(other.path(), &package.bytes, package.pins(), &cancel).unwrap_err(),
            lsfg_prepare::Error::Cancelled
        );
        assert!(!other.path().join("lsfg-cache").exists());
        assert!(!other.path().join("lsfg-packages").exists());
    }
}

//! Retoque's mirror of third-party components: byte-identical upstream files plus explicitly pinned generated
//! packages, published as release assets of one repository kept apart from Retoque's own. Ordinary consumers keep
//! their upstream size and SHA-256 pin, try the mirror first and fall back to the upstream URL, so a missing or
//! altered mirror file never installs anything the upstream pin would refuse. The generated LSFG package instead
//! has its own compiled pins and no upstream fallback (`lsfg_bundle`).
use std::io;

pub const REPO: &str = "gabrielmaialva33/retoque-components";
pub const ASSET_PREFIX: &str = "https://github.com/gabrielmaialva33/retoque-components/releases/download/";
/// Release holding the mirror's catalogs (`components.json`, `models.json`).
pub const CATALOG_TAG: &str = "catalog";

pub fn asset_url(tag: &str, name: &str) -> String {
    format!("{ASSET_PREFIX}{tag}/{name}")
}

fn safe_segment(seg: &str) -> bool {
    !seg.is_empty()
        && seg.len() <= 128
        && seg != "."
        && seg != ".."
        && !seg.ends_with(['.', ' '])
        && seg
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || matches!(b, b'.' | b'-' | b'_'))
}

/// `(tag, asset)` of a well-formed mirror release-asset URL on github.com, else `None`.
pub fn split_asset_url(value: &str) -> Option<(&str, &str)> {
    let u = value.parse::<ureq::http::Uri>().ok()?;
    let host = u.host()?;
    let authority = u.authority()?;
    if u.scheme_str() != Some("https")
        || host != "github.com"
        || !(authority.as_str() == host || authority.as_str() == "github.com:443")
        || value.contains('#')
        || u.query().is_some()
        || u.path().contains('%')
    {
        return None;
    }
    let (tag, asset) = value.strip_prefix(ASSET_PREFIX)?.split_once('/')?;
    (safe_segment(tag) && safe_segment(asset)).then_some((tag, asset))
}

pub fn allowed_asset_url(value: &str) -> bool {
    split_asset_url(value).is_some()
}

/// GitHub answers a release-asset request with a redirect to one of its blob hosts.
pub fn allowed_redirect(value: &str) -> bool {
    let Ok(u) = value.parse::<ureq::http::Uri>() else {
        return false;
    };
    let Some(host) = u.host() else { return false };
    u.scheme_str() == Some("https")
        && u.authority().is_some_and(|a| a.as_str() == host)
        && !value.contains('#')
        && matches!(
            host,
            "release-assets.githubusercontent.com" | "objects.githubusercontent.com"
        )
}

/// Runs `attempt` on each URL in order and returns the first success; the error is the upstream one, which is
/// the source a user can check by hand.
pub fn first_ok<T>(urls: &[String], mut attempt: impl FnMut(&str) -> io::Result<T>) -> io::Result<T> {
    let mut last = io::Error::new(io::ErrorKind::NotFound, "no download source");
    for url in urls {
        match attempt(url) {
            Ok(v) => return Ok(v),
            Err(e) => last = e,
        }
    }
    Err(last)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn mirror_urls_are_strict() {
        let ok = asset_url("dlss-310.9.16", "nvngx_dlss.dll");
        assert_eq!(split_asset_url(&ok), Some(("dlss-310.9.16", "nvngx_dlss.dll")));
        for bad in [
            "http://github.com/gabrielmaialva33/retoque-components/releases/download/a/b.zip",
            "https://github.com:444/gabrielmaialva33/retoque-components/releases/download/a/b.zip",
            "https://github.com/gabrielmaialva33/retoque-components/releases/download/a/b.zip?x=1",
            "https://github.com/gabrielmaialva33/retoque-components/releases/download/a/b.zip#f",
            "https://github.com/gabrielmaialva33/retoque-components/releases/download/a/%2e%2e",
            "https://github.com/gabrielmaialva33/retoque-components/releases/download/../b.zip",
            "https://github.com/gabrielmaialva33/retoque-components/releases/download/a/b/c.zip",
            "https://github.com/other/retoque-components/releases/download/a/b.zip",
            "https://evil.example/gabrielmaialva33/retoque-components/releases/download/a/b.zip",
        ] {
            assert!(!allowed_asset_url(bad), "{bad}");
        }
        assert!(allowed_redirect("https://release-assets.githubusercontent.com/x"));
        assert!(!allowed_redirect("https://evil.example/x"));
        assert!(!allowed_redirect("http://objects.githubusercontent.com/x"));
    }

    #[test]
    fn first_ok_falls_back_and_reports_the_last_error() {
        let urls = vec!["a".to_owned(), "b".to_owned()];
        let mut seen = Vec::new();
        let got = first_ok(&urls, |u| {
            seen.push(u.to_owned());
            if u == "b" { Ok(2) } else { Err(io::Error::other("down")) }
        });
        assert_eq!(got.unwrap(), 2);
        assert_eq!(seen, ["a", "b"]);
        let err = first_ok::<()>(&urls, |u| Err(io::Error::other(u.to_owned()))).unwrap_err();
        assert_eq!(err.to_string(), "b");
    }
}

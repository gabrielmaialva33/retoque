//! Linux desktop integration: the app registers its own menu entry and icon, as the Windows setup makes shortcuts.
//!
//! `packaging/linux/retoque.desktop` is the template; `Exec` and `TryExec` point at the running executable, so an
//! extracted tarball shows up in the launcher with its icon. An entry without [`MARKER`] belongs to the user and is
//! never replaced; ours is rewritten only when it differs (the app moved, the template changed).
use std::{
    fs, io,
    path::{Path, PathBuf},
};

/// Marks a desktop entry this module wrote.
pub const MARKER: &str = "X-Retoque-Managed=true";
const TEMPLATE: &str = include_str!("../../../packaging/linux/retoque.desktop");
const ICON_PNG: &[u8] = include_bytes!("../assets/retoque-256.png");
const ICON_SVG: &[u8] = include_bytes!("../assets/retoque.svg");

/// `$XDG_DATA_HOME`, or `~/.local/share`.
pub fn data_home() -> Option<PathBuf> {
    std::env::var_os("XDG_DATA_HOME")
        .filter(|s| !s.is_empty())
        .map(PathBuf::from)
        .filter(|p| p.is_absolute())
        .or_else(|| std::env::var_os("HOME").map(|p| PathBuf::from(p).join(".local/share")))
        .filter(|p| p.is_absolute())
}

/// The entry for `exe`, or `None` when its path would need desktop-entry escaping (quotes, `$`, `%`, backslashes,
/// control characters): such a path is skipped rather than written wrong.
pub fn entry_for(exe: &Path) -> Option<String> {
    let path = exe.to_str()?;
    if !exe.is_absolute()
        || path
            .chars()
            .any(|c| c.is_control() || matches!(c, '"' | '`' | '$' | '\\' | '%'))
    {
        return None;
    }
    let mut out = String::with_capacity(TEMPLATE.len() + 2 * path.len() + 64);
    for line in TEMPLATE.lines() {
        if line.starts_with("Exec=") {
            out.push_str(&format!("TryExec={path}\nExec=\"{path}\"\n"));
        } else if !line.starts_with("TryExec=") && line != MARKER {
            out.push_str(line);
            out.push('\n');
        }
    }
    out.push_str(MARKER);
    out.push('\n');
    Some(out)
}

/// Whether to write `wanted` over what is there now.
pub fn should_write(existing: Option<&str>, wanted: &str) -> bool {
    match existing {
        None => true,
        Some(text) => text.lines().any(|l| l.trim() == MARKER) && text != wanted,
    }
}

/// Writes the icons and, per [`should_write`], the entry under `data_home`. Returns whether the entry was written.
pub fn ensure(data_home: &Path, exe: &Path) -> io::Result<bool> {
    let icons = data_home.join("icons/hicolor");
    write_if_changed(&icons.join("256x256/apps/retoque.png"), ICON_PNG)?;
    write_if_changed(&icons.join("scalable/apps/retoque.svg"), ICON_SVG)?;
    let Some(wanted) = entry_for(exe) else {
        return Ok(false);
    };
    let path = data_home.join("applications/retoque.desktop");
    let existing = match fs::read_to_string(&path) {
        Ok(text) => Some(text),
        Err(e) if e.kind() == io::ErrorKind::NotFound => None,
        Err(e) => return Err(e),
    };
    if !should_write(existing.as_deref(), &wanted) {
        return Ok(false);
    }
    write_if_changed(&path, wanted.as_bytes())?;
    Ok(true)
}

/// Registers the running executable, unless `RETOQUE_NO_DESKTOP_ENTRY` is set or it runs from the temporary
/// folder (an archive manager's preview). Failures are logged, never shown: the app works without a menu entry.
pub fn register_current() {
    if std::env::var_os("RETOQUE_NO_DESKTOP_ENTRY").is_some() {
        return;
    }
    let Some(exe) = std::env::current_exe().ok().and_then(|p| fs::canonicalize(p).ok()) else {
        return;
    };
    if fs::canonicalize(std::env::temp_dir()).is_ok_and(|tmp| exe.starts_with(tmp)) {
        return;
    }
    let Some(home) = data_home() else {
        return;
    };
    match ensure(&home, &exe) {
        Ok(true) => crate::applog::line(format_args!("desktop entry written for {}", exe.display())),
        Ok(false) => {}
        Err(e) => crate::applog::line(format_args!("desktop entry not written: {e}")),
    }
}

fn write_if_changed(path: &Path, bytes: &[u8]) -> io::Result<()> {
    if fs::read(path).is_ok_and(|old| old == bytes) {
        return Ok(());
    }
    let dir = path.parent().ok_or_else(|| io::Error::other("no parent folder"))?;
    fs::create_dir_all(dir)?;
    let tmp = dir.join(format!(
        ".{}.retoque-tmp",
        path.file_name().and_then(|n| n.to_str()).unwrap_or("file")
    ));
    fs::write(&tmp, bytes)?;
    fs::rename(&tmp, path).inspect_err(|_| {
        let _ = fs::remove_file(&tmp);
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn scratch(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("retoque-desktop-{name}-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        dir
    }

    #[test]
    fn the_entry_points_at_the_executable_and_names_the_icon() {
        let entry = entry_for(Path::new("/opt/My Apps/retoque-app")).unwrap();
        assert!(entry.starts_with("[Desktop Entry]\n"));
        assert!(entry.contains("\nExec=\"/opt/My Apps/retoque-app\"\n"));
        assert!(entry.contains("\nTryExec=/opt/My Apps/retoque-app\n"));
        assert!(entry.contains("\nIcon=retoque\n"));
        assert!(entry.contains("\nStartupWMClass=retoque\n"));
        assert!(entry.ends_with(&format!("{MARKER}\n")));
        assert_eq!(entry.matches("Exec=").count(), 2);
    }

    #[test]
    fn paths_that_need_escaping_are_skipped() {
        for bad in [
            "relative/retoque-app",
            "/a$b/retoque-app",
            "/a\"b/retoque-app",
            "/a%b/x",
            "/a\\b/x",
            "/a\nb/x",
        ] {
            assert_eq!(entry_for(Path::new(bad)), None, "{bad:?}");
        }
    }

    #[test]
    fn only_our_own_entry_is_replaced() {
        let wanted = entry_for(Path::new("/opt/retoque-app")).unwrap();
        assert!(should_write(None, &wanted));
        assert!(!should_write(Some(&wanted), &wanted));
        let moved = entry_for(Path::new("/home/x/Apps/retoque-app")).unwrap();
        assert!(should_write(Some(&moved), &wanted));
        let users = "[Desktop Entry]\nType=Application\nName=Retoque\nExec=/somewhere/retoque-app\n";
        assert!(!should_write(Some(users), &wanted));
    }

    #[test]
    fn ensure_writes_icons_and_entry_and_keeps_a_users_entry() {
        let home = scratch("ensure");
        let exe = Path::new("/opt/retoque/retoque-app");
        assert!(ensure(&home, exe).unwrap());
        assert_eq!(
            fs::read(home.join("icons/hicolor/256x256/apps/retoque.png")).unwrap(),
            ICON_PNG
        );
        assert_eq!(
            fs::read(home.join("icons/hicolor/scalable/apps/retoque.svg")).unwrap(),
            ICON_SVG
        );
        let entry = home.join("applications/retoque.desktop");
        assert_eq!(fs::read_to_string(&entry).unwrap(), entry_for(exe).unwrap());
        assert!(!ensure(&home, exe).unwrap(), "an unchanged entry is not rewritten");

        let users = "[Desktop Entry]\nType=Application\nName=Retoque\nExec=/mine/retoque-app\n";
        fs::write(&entry, users).unwrap();
        assert!(!ensure(&home, exe).unwrap());
        assert_eq!(fs::read_to_string(&entry).unwrap(), users);
        assert!(
            fs::read_dir(home.join("applications")).unwrap().count() == 1,
            "no temporary file left"
        );
        fs::remove_dir_all(&home).unwrap();
    }
}

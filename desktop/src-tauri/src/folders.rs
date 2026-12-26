use std::path::PathBuf;

use chrono::Local;

fn data_folder() -> Result<PathBuf, String> {
    let missing = || "Your user folder could not be found, so there is nowhere to save backups.".to_string();
    if cfg!(target_os = "macos") {
        Ok(dirs::home_dir().ok_or_else(missing)?.join("Library/Application Support/Glassly CFW Flasher"))
    } else if cfg!(windows) {
        Ok(dirs::data_local_dir().ok_or_else(missing)?.join("Glassly CFW Flasher"))
    } else {
        Ok(dirs::data_dir().ok_or_else(missing)?.join("glassly-cfw-flasher"))
    }
}

pub fn backups() -> Result<PathBuf, String> {
    let folder = data_folder()?.join("backups");
    std::fs::create_dir_all(&folder).map_err(|error| format!("Could not create {}: {error}", folder.display()))?;
    Ok(folder)
}

pub fn new_session(device: &str, mode: &str) -> Result<PathBuf, String> {
    let folder = backups()?.join(format!("{device}-{mode}-{}", Local::now().format("%Y%m%d-%H%M%S")));
    std::fs::create_dir(&folder).map_err(|error| format!("Could not create {}: {error}", folder.display()))?;
    Ok(folder)
}

use serde::Deserialize;

const DEVICES: &str = include_str!("../../src/devices.json");

const PLATFORM: &str = if cfg!(target_os = "macos") {
    "darwin"
} else if cfg!(windows) {
    "win32"
} else {
    "linux"
};

#[derive(Deserialize)]
pub struct Device {
    pub key: String,
    pub name: String,
    modes: Vec<String>,
    platforms: Vec<String>,
    elevate: Vec<String>,
}

impl Device {
    pub fn needs_admin(&self) -> bool {
        self.elevate.iter().any(|platform| platform == PLATFORM)
    }
}

pub fn device_for(key: &str, mode: &str) -> Result<Device, String> {
    let devices: Vec<Device> = serde_json::from_str(DEVICES).map_err(|error| error.to_string())?;
    let device = devices
        .into_iter()
        .find(|device| device.key == key && device.platforms.iter().any(|platform| platform == PLATFORM))
        .ok_or_else(|| format!("{key} can't be flashed from this computer."))?;
    if !device.modes.iter().any(|offered| offered == mode) {
        return Err(format!("{} does not support {mode}.", device.name));
    }
    Ok(device)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_offered_modes_are_accepted() {
        assert_eq!(device_for("zero2", "install").ok().unwrap().name, "8BitDo Zero 2");
        assert!(device_for("zero2", "restore-backup").is_err());
        assert!(device_for("aizo-tm21", "install").is_err());
        assert!(device_for("rokid", "install").is_err());
    }

    #[test]
    fn iine_controllers_need_an_administrator_everywhere() {
        assert!(device_for("gamebrick", "backup").ok().unwrap().needs_admin());
        assert!(!device_for("memomind", "backup").ok().unwrap().needs_admin());
    }
}

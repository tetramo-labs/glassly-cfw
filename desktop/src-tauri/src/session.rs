use std::fs::File;
use std::io::{Read, Seek, SeekFrom};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::time::Duration;

use serde::Serialize;
use serde_json::Value;
use tauri::ipc::Channel;
use tempfile::TempDir;

use crate::launch::{self, Failure, Launch};
use crate::{folders, registry};

const POLL: Duration = Duration::from_millis(100);

#[derive(Clone, Serialize)]
#[serde(tag = "type", rename_all = "kebab-case")]
pub enum Event {
    Worker { event: Value },
    Declined,
    Failed { message: String },
    Exited { code: i32, errors: String },
}

#[derive(Default)]
pub struct Sessions {
    cancel_file: Arc<Mutex<Option<PathBuf>>>,
}

impl Sessions {
    pub fn running(&self) -> bool {
        self.cancel_file.lock().unwrap().is_some()
    }

    pub fn cancel(&self) -> Result<(), String> {
        match &*self.cancel_file.lock().unwrap() {
            Some(path) => File::create(path).map(drop).map_err(|error| format!("Could not cancel: {error}")),
            None => Ok(()),
        }
    }

    pub fn start(
        &self,
        device: &str,
        mode: &str,
        backup: Option<PathBuf>,
        channel: Channel<Event>,
    ) -> Result<PathBuf, String> {
        let mut cancel_file = self.cancel_file.lock().unwrap();
        if cancel_file.is_some() {
            return Err("The flasher is still working. Wait for it to finish.".into());
        }
        let device = registry::device_for(device, mode)?;
        let worker = launch::worker_path()?;
        let files = tempfile::Builder::new()
            .prefix("glassly-flasher-")
            .tempdir()
            .map_err(|error| format!("Could not create a temporary folder: {error}"))?;
        let events = files.path().join("events.jsonl");
        File::create(&events).map_err(|error| format!("Could not create {}: {error}", events.display()))?;
        let output = folders::new_session(&device.key, mode)?;
        let cancel = files.path().join("cancel");
        let arguments = arguments(&device.key, mode, &output, &events, &cancel, backup.as_deref());
        *cancel_file = Some(cancel);
        let running = Arc::clone(&self.cancel_file);
        std::thread::spawn(move || {
            let last = follow(&worker, &arguments, device.needs_admin(), &files, &events, &channel);
            *running.lock().unwrap() = None;
            let _ = channel.send(last);
        });
        Ok(output)
    }
}

fn arguments(
    device: &str,
    mode: &str,
    output: &Path,
    events: &Path,
    cancel: &Path,
    backup: Option<&Path>,
) -> Vec<String> {
    let text = |path: &Path| path.to_string_lossy().into_owned();
    let mut arguments = vec!["--worker".into(), device.into(), mode.into()];
    arguments.extend(["--output".into(), text(output), "--events".into(), text(events)]);
    arguments.extend(["--cancel".into(), text(cancel)]);
    if let Some(backup) = backup {
        arguments.extend(["--backup".into(), text(backup)]);
    }
    #[cfg(unix)]
    arguments.extend(["--owner".into(), unsafe { libc::getuid() }.to_string()]);
    arguments
}

fn follow(
    worker: &Path,
    arguments: &[String],
    admin: bool,
    files: &TempDir,
    events: &Path,
    channel: &Channel<Event>,
) -> Event {
    let errors = files.path().join("errors.txt");
    let mut process = match launch::start(&Launch { worker, arguments, admin, errors: &errors }) {
        Ok(process) => process,
        #[cfg(windows)]
        Err(Failure::Declined) => return Event::Declined,
        Err(Failure::Failed(message)) => return Event::Failed { message },
    };
    let mut lines = Lines::default();
    loop {
        let finished = process.exit_code();
        for event in lines.read(events) {
            let _ = channel.send(Event::Worker { event });
        }
        match finished {
            Ok(None) => std::thread::sleep(POLL),
            Ok(Some(code)) => {
                let errors = std::fs::read(&errors)
                    .map(|text| String::from_utf8_lossy(&text).trim().to_string())
                    .unwrap_or_default();
                return if launch::declined(code, &errors) { Event::Declined } else { Event::Exited { code, errors } };
            }
            Err(error) => return Event::Failed { message: format!("Lost track of the flasher: {error}") },
        }
    }
}

#[derive(Default)]
struct Lines {
    offset: u64,
    partial: Vec<u8>,
}

impl Lines {
    fn read(&mut self, path: &Path) -> Vec<Value> {
        let mut added = Vec::new();
        let read = File::open(path).and_then(|mut file| {
            file.seek(SeekFrom::Start(self.offset))?;
            file.read_to_end(&mut added)
        });
        if read.is_err() {
            return Vec::new();
        }
        self.offset += added.len() as u64;
        self.partial.extend(added);
        let Some(end) = self.partial.iter().rposition(|byte| *byte == b'\n') else { return Vec::new() };
        let rest = self.partial.split_off(end + 1);
        let complete = std::mem::replace(&mut self.partial, rest);
        complete.split(|byte| *byte == b'\n').filter_map(|line| serde_json::from_slice(line).ok()).collect()
    }
}

#[cfg(test)]
mod tests {
    use std::io::Write;

    use serde_json::json;

    use super::*;

    #[test]
    fn events_are_read_once_and_only_when_their_line_is_complete() {
        let folder = tempfile::tempdir().unwrap();
        let path = folder.path().join("events.jsonl");
        let mut file = File::create(&path).unwrap();
        let mut lines = Lines::default();
        file.write_all(b"{\"type\":\"status\"}\n{\"type\":\"lo").unwrap();
        assert_eq!(lines.read(&path), [json!({"type": "status"})]);
        assert!(lines.read(&path).is_empty());
        file.write_all("g\",\"text\":\"é\"}\n".as_bytes()).unwrap();
        assert_eq!(lines.read(&path), [json!({"type": "log", "text": "é"})]);
    }

    #[test]
    fn the_worker_gets_its_folders_and_the_chosen_backup() {
        let built = arguments(
            "gamebrick",
            "restore-backup",
            Path::new("/o"),
            Path::new("/e"),
            Path::new("/c"),
            Some(Path::new("/b/flash-pass1.bin")),
        );
        assert_eq!(
            built[..11],
            [
                "--worker",
                "gamebrick",
                "restore-backup",
                "--output",
                "/o",
                "--events",
                "/e",
                "--cancel",
                "/c",
                "--backup",
                "/b/flash-pass1.bin"
            ]
        );
    }
}

use std::path::PathBuf;
use std::process::{Command, Stdio};

use serde::{Deserialize, Serialize};

use crate::launch;

#[derive(Deserialize, Serialize)]
pub struct Request {
    device: String,
    mode: String,
    output: PathBuf,
    transcript: Vec<(u64, String, String)>,
}

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
struct Reply {
    report_id: Option<String>,
    error: Option<String>,
}

pub fn upload(request: &Request) -> Result<String, String> {
    let failed = |error: String| format!("The logs were not uploaded: {error}");
    let folder = tempfile::tempdir().map_err(|error| failed(error.to_string()))?;
    let path = folder.path().join("request.json");
    let body = serde_json::to_vec(request).map_err(|error| failed(error.to_string()))?;
    std::fs::write(&path, body).map_err(|error| failed(error.to_string()))?;
    let mut command = Command::new(launch::worker_path()?);
    command.arg("--upload").arg(&path).stdin(Stdio::null());
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(windows_sys::Win32::System::Threading::CREATE_NO_WINDOW);
    }
    let finished = command.output().map_err(|error| failed(error.to_string()))?;
    let reply: Reply = serde_json::from_slice(&finished.stdout)
        .map_err(|_| failed(String::from_utf8_lossy(&finished.stderr).trim().to_string()))?;
    reply.report_id.ok_or_else(|| reply.error.unwrap_or_else(|| failed("no report ID came back.".into())))
}

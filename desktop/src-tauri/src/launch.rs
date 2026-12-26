use std::path::{Path, PathBuf};

use std::process::Command;

pub enum Failure {
    #[cfg(windows)]
    Declined,
    Failed(String),
}

pub struct Launch<'a> {
    pub worker: &'a Path,
    pub arguments: &'a [String],
    pub admin: bool,
    pub errors: &'a Path,
}

pub fn worker_path() -> Result<PathBuf, String> {
    #[cfg(debug_assertions)]
    if let Some(path) = std::env::var_os("GLASSLY_FLASHER_WORKER") {
        return Ok(path.into());
    }
    let name = if cfg!(windows) { "glassly-flasher-worker.exe" } else { "glassly-flasher-worker" };
    let app = std::env::current_exe().map_err(|error| error.to_string())?;
    let worker = app.with_file_name(name);
    if worker.is_file() {
        Ok(worker)
    } else {
        Err(format!("{} is missing. Install the Flash Tool again.", worker.display()))
    }
}

#[cfg(not(windows))]
mod platform {
    use std::fs::File;
    use std::os::unix::process::ExitStatusExt;
    use std::process::{Child, Stdio};

    use super::*;

    pub struct Process(Child);

    impl Process {
        pub fn exit_code(&mut self) -> std::io::Result<Option<i32>> {
            Ok(self.0.try_wait()?.map(|status| status.code().unwrap_or_else(|| -status.signal().unwrap_or(1))))
        }
    }

    pub fn is_admin() -> bool {
        unsafe { libc::geteuid() == 0 }
    }

    #[cfg(target_os = "macos")]
    fn elevated(launch: &Launch) -> Result<Command, Failure> {
        const PROMPT: &str = "Glassly Flash Tool needs administrator access to talk to the controller over USB.";
        let worker = launch.worker.to_string_lossy();
        let line: Vec<String> = std::iter::once(worker.as_ref())
            .chain(launch.arguments.iter().map(String::as_str))
            .map(crate::quoting::shell)
            .collect();
        let script = format!(
            "do shell script {} with prompt {} with administrator privileges",
            crate::quoting::applescript(&format!("{} >/dev/null 2>&1", line.join(" "))),
            crate::quoting::applescript(PROMPT),
        );
        let mut command = Command::new("/usr/bin/osascript");
        command.arg("-e").arg(script);
        Ok(command)
    }

    #[cfg(target_os = "linux")]
    fn elevated(launch: &Launch) -> Result<Command, Failure> {
        let mut command = Command::new("pkexec");
        command.arg(readable_by_root(launch)?).args(launch.arguments);
        Ok(command)
    }

    // external(AppImage): it runs from a FUSE mount only its user can read, so root gets a copy of the worker.
    #[cfg(target_os = "linux")]
    fn readable_by_root(launch: &Launch) -> Result<PathBuf, Failure> {
        if std::env::var_os("APPIMAGE").is_none() {
            return Ok(launch.worker.to_path_buf());
        }
        let copy = launch.errors.with_file_name("glassly-flasher-worker");
        std::fs::copy(launch.worker, &copy)
            .map_err(|error| Failure::Failed(format!("Could not prepare the flasher: {error}")))?;
        Ok(copy)
    }

    pub fn start(launch: &Launch) -> Result<Process, Failure> {
        let mut command = if launch.admin && !is_admin() {
            elevated(launch)?
        } else {
            let mut command = Command::new(launch.worker);
            command.args(launch.arguments);
            command
        };
        let errors = File::create(launch.errors).map_err(|error| Failure::Failed(error.to_string()))?;
        command.stdin(Stdio::null()).stdout(Stdio::null()).stderr(errors).spawn().map(Process).map_err(|error| {
            Failure::Failed(if launch.admin && error.kind() == std::io::ErrorKind::NotFound {
                "pkexec is not installed, so the flasher can't ask for administrator access. Install polkit and start \
                 again."
                    .into()
            } else {
                format!("Could not start the flasher: {error}")
            })
        })
    }

    pub fn declined(exit_code: i32, errors: &str) -> bool {
        let dismissed = ["-128", "Not authorized", "dismissed"].iter().any(|sign| errors.contains(sign));
        dismissed || (cfg!(target_os = "linux") && matches!(exit_code, 126 | 127))
    }
}

#[cfg(windows)]
mod platform {
    use std::fs::File;
    use std::os::windows::ffi::OsStrExt;
    use std::os::windows::process::CommandExt;
    use std::process::{Child, Stdio};

    use windows_sys::Win32::Foundation::{CloseHandle, GetLastError, ERROR_CANCELLED, HANDLE, WAIT_OBJECT_0};
    use windows_sys::Win32::System::Com::{CoInitializeEx, COINIT_APARTMENTTHREADED, COINIT_DISABLE_OLE1DDE};
    use windows_sys::Win32::System::Threading::{GetExitCodeProcess, WaitForSingleObject, CREATE_NO_WINDOW};
    use windows_sys::Win32::UI::Shell::{
        IsUserAnAdmin, ShellExecuteExW, SEE_MASK_NOASYNC, SEE_MASK_NOCLOSEPROCESS, SHELLEXECUTEINFOW,
    };
    use windows_sys::Win32::UI::WindowsAndMessaging::SW_HIDE;

    use super::*;

    pub enum Process {
        Plain(Child),
        Elevated(Elevated),
    }

    impl Process {
        pub fn exit_code(&mut self) -> std::io::Result<Option<i32>> {
            match self {
                Process::Plain(child) => Ok(child.try_wait()?.map(|status| status.code().unwrap_or(1))),
                Process::Elevated(process) => process.exit_code(),
            }
        }
    }

    pub struct Elevated(HANDLE);

    impl Elevated {
        fn exit_code(&self) -> std::io::Result<Option<i32>> {
            if unsafe { WaitForSingleObject(self.0, 0) } != WAIT_OBJECT_0 {
                return Ok(None);
            }
            let mut code = 0;
            if unsafe { GetExitCodeProcess(self.0, &mut code) } == 0 {
                return Err(std::io::Error::last_os_error());
            }
            Ok(Some(code as i32))
        }
    }

    impl Drop for Elevated {
        fn drop(&mut self) {
            unsafe { CloseHandle(self.0) };
        }
    }

    fn wide(text: &std::ffi::OsStr) -> Vec<u16> {
        text.encode_wide().chain(std::iter::once(0)).collect()
    }

    fn could_not_start(error: std::io::Error) -> Failure {
        Failure::Failed(format!("Could not start the flasher: {error}"))
    }

    pub fn start(launch: &Launch) -> Result<Process, Failure> {
        if launch.admin && unsafe { IsUserAnAdmin() } == 0 {
            return start_elevated(launch).map(Process::Elevated);
        }
        let errors = File::create(launch.errors).map_err(could_not_start)?;
        Command::new(launch.worker)
            .args(launch.arguments)
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(errors)
            .creation_flags(CREATE_NO_WINDOW)
            .spawn()
            .map(Process::Plain)
            .map_err(could_not_start)
    }

    fn start_elevated(launch: &Launch) -> Result<Elevated, Failure> {
        let verb = wide("runas".as_ref());
        let file = wide(launch.worker.as_os_str());
        let line: Vec<String> = launch.arguments.iter().map(|argument| crate::quoting::windows(argument)).collect();
        let parameters = wide(line.join(" ").as_ref());
        let mut info: SHELLEXECUTEINFOW = unsafe { std::mem::zeroed() };
        info.cbSize = std::mem::size_of::<SHELLEXECUTEINFOW>() as u32;
        info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
        info.lpVerb = verb.as_ptr();
        info.lpFile = file.as_ptr();
        info.lpParameters = parameters.as_ptr();
        info.nShow = SW_HIDE;
        let started = unsafe {
            CoInitializeEx(std::ptr::null(), (COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE) as u32);
            ShellExecuteExW(&mut info)
        };
        if started != 0 {
            return Ok(Elevated(info.hProcess));
        }
        match unsafe { GetLastError() } {
            ERROR_CANCELLED => Err(Failure::Declined),
            code => Err(could_not_start(std::io::Error::from_raw_os_error(code as i32))),
        }
    }

    pub fn declined(_exit_code: i32, _errors: &str) -> bool {
        false
    }
}

pub use platform::{declined, start};

#[cfg(all(test, not(windows)))]
mod tests {
    use super::*;

    #[test]
    fn a_dismissed_password_prompt_is_not_a_crash() {
        assert!(declined(1, "0:310: execution error: User canceled. (-128)"));
        assert!(!declined(1, "Traceback (most recent call last)"));
    }
}

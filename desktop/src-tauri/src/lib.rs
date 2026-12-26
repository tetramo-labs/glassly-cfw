mod folders;
mod launch;
mod quoting;
mod registry;
mod reports;
mod session;

use std::path::PathBuf;

use tauri::ipc::Channel;
use tauri::{AppHandle, Emitter, Manager, RunEvent, State};
use tauri_plugin_opener::OpenerExt;

use session::{Event, Sessions};

const CLOSE_BLOCKED: &str = "close-blocked";

#[tauri::command]
fn start(
    sessions: State<Sessions>,
    device: String,
    mode: String,
    backup: Option<PathBuf>,
    events: Channel<Event>,
) -> Result<PathBuf, String> {
    sessions.start(&device, &mode, backup, events)
}

#[tauri::command]
fn cancel(sessions: State<Sessions>) -> Result<(), String> {
    sessions.cancel()
}

#[tauri::command]
fn backups_folder() -> Result<PathBuf, String> {
    folders::backups()
}

#[tauri::command]
fn open_backups(app: AppHandle, session: Option<PathBuf>) -> Result<(), String> {
    let backups = folders::backups()?;
    let folder = session.filter(|folder| folder.starts_with(&backups) && folder.is_dir()).unwrap_or(backups);
    app.opener().open_path(folder.to_string_lossy(), None::<&str>).map_err(|error| error.to_string())
}

#[tauri::command]
async fn upload_logs(request: reports::Request) -> Result<String, String> {
    tauri::async_runtime::spawn_blocking(move || reports::upload(&request)).await.map_err(|error| error.to_string())?
}

fn block_close(app: &AppHandle) -> bool {
    let running = app.state::<Sessions>().running();
    if running {
        let _ = app.emit(CLOSE_BLOCKED, ());
    }
    running
}

#[cfg(target_os = "macos")]
fn menu(app: &AppHandle) -> tauri::Result<tauri::menu::Menu<tauri::Wry>> {
    use tauri::menu::{AboutMetadata, MenuBuilder, MenuItemBuilder, SubmenuBuilder};

    let quit = MenuItemBuilder::with_id("quit", "Quit Glassly Flash Tool").accelerator("Cmd+Q").build(app)?;
    let about = SubmenuBuilder::new(app, "Glassly Flash Tool")
        .about(Some(AboutMetadata::default()))
        .separator()
        .hide()
        .hide_others()
        .show_all()
        .separator()
        .item(&quit)
        .build()?;
    let edit = SubmenuBuilder::new(app, "Edit").copy().select_all().build()?;
    let window = SubmenuBuilder::new(app, "Window").minimize().fullscreen().separator().close_window().build()?;
    MenuBuilder::new(app).items(&[&about, &edit, &window]).build()
}

pub fn run() {
    let builder = tauri::Builder::default()
        .plugin(tauri_plugin_dialog::init())
        .plugin(tauri_plugin_opener::init())
        .plugin(tauri_plugin_process::init())
        .plugin(tauri_plugin_updater::Builder::new().build())
        .manage(Sessions::default())
        .invoke_handler(tauri::generate_handler![start, cancel, backups_folder, open_backups, upload_logs]);
    #[cfg(target_os = "macos")]
    let builder = builder.menu(menu).on_menu_event(|app, event| {
        if event.id() == "quit" && !block_close(app) {
            app.exit(0);
        }
    });
    builder
        .on_window_event(|window, event| {
            if let tauri::WindowEvent::CloseRequested { api, .. } = event {
                if block_close(window.app_handle()) {
                    api.prevent_close();
                }
            }
        })
        .build(tauri::generate_context!())
        .expect("the app starts")
        .run(|app, event| {
            if let RunEvent::ExitRequested { api, .. } = event {
                if block_close(app) {
                    api.prevent_exit();
                }
            }
        });
}

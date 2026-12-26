fn main() {
    println!("cargo:rerun-if-changed=../src/devices.json");
    tauri_build::build()
}

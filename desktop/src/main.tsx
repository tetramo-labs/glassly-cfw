import "@/styles.css"

import {getVersion} from "@tauri-apps/api/app"
import {StrictMode} from "react"
import {createRoot} from "react-dom/client"

import {App} from "@/App"

const root = createRoot(document.getElementById("root")!)
root.render(
  <StrictMode>
    <App version={await getVersion()} />
  </StrictMode>,
)

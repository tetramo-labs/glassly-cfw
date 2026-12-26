import {relaunch} from "@tauri-apps/plugin-process"
import {check, type Update} from "@tauri-apps/plugin-updater"
import {useEffect, useState} from "react"

import {Button} from "./ui"

export function UpdateNotice({busy}: {busy: boolean}) {
  const [update, setUpdate] = useState<Update | null>(null)
  const [installing, setInstalling] = useState(false)
  const [error, setError] = useState<string | null>(null)

  useEffect(() => {
    check()
      .then(setUpdate)
      .catch((reason) => console.warn(`Update check failed: ${reason}`))
  }, [])

  if (!update) return null

  const install = async () => {
    setInstalling(true)
    setError(null)
    try {
      await update.downloadAndInstall()
      await relaunch()
    } catch (reason) {
      setError(`The update was not installed: ${reason}. Try again, or download it from the releases page.`)
      setInstalling(false)
    }
  }

  return (
    <div className="flex flex-col gap-2 text-foreground">
      <span>Version {update.version} is available.</span>
      {error && <span className="text-destructive">{error}</span>}
      <Button
        compact
        text={installing ? "Updating…" : "Update and restart"}
        disabled={busy || installing}
        onClick={() => void install()}
      />
    </div>
  )
}

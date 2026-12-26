import {Channel, invoke} from "@tauri-apps/api/core"
import {useCallback, useState} from "react"

import {checkMode, type Device, type Installed, type Mode} from "@/devices"
import {advance, newSession, type Session, type SessionEvent} from "@/session"

export function useSession(version: string) {
  const [session, setSession] = useState<Session | null>(null)
  const [installed, setInstalled] = useState<Record<string, Installed>>({})
  const [cancelling, setCancelling] = useState(false)

  const start = useCallback(
    async (device: Device, mode: Mode, backup: string | null = null) => {
      setCancelling(false)
      setSession(newSession(device, mode, version, Date.now()))
      if (mode === checkMode(device)) {
        setInstalled((known) => Object.fromEntries(Object.entries(known).filter(([key]) => key !== device.key)))
      }
      const events = new Channel<SessionEvent>()
      events.onmessage = (event) => {
        if (event.type === "worker" && event.event.type === "installed") {
          const {id, version: installedVersion, revision} = event.event
          setInstalled((known) => ({...known, [device.key]: {id, version: installedVersion, revision}}))
        }
        setSession((current) => current && advance(current, event, device, Date.now()))
      }
      try {
        const output = await invoke<string>("start", {device: device.key, mode, backup, events})
        setSession((current) => current && {...current, output})
      } catch (reason) {
        setSession((current) => current && advance(current, {type: "failed", message: `${reason}`}, device, Date.now()))
      }
    },
    [version],
  )

  const cancel = useCallback(async () => {
    setCancelling(true)
    await invoke("cancel")
  }, [])

  const clear = useCallback(() => setSession(null), [])

  return {session, installed, cancelling, start, cancel, clear}
}

import {invoke} from "@tauri-apps/api/core"
import {listen} from "@tauri-apps/api/event"
import {open} from "@tauri-apps/plugin-dialog"
import {useEffect, useState} from "react"

import {fetchCounts, type InstallCounts} from "@/compatibility"
import {DevicePage} from "@/components/DevicePage"
import {Sidebar} from "@/components/Sidebar"
import {Dialog} from "@/components/ui"
import {devicesHere} from "@/devices"
import {useSession} from "@/useSession"

interface Notice {
  title: string
  message: string
}

const STILL_WORKING: Notice = {
  title: "The flasher is still working",
  message:
    "Closing it now could leave the device unusable. Wait for it to finish, or press Cancel while it is waiting for the device.",
}

const UPLOAD_CONTENTS =
  "This sends the session's log to Glassly for support. It holds the lines in the log, the session's records and the end of its Bluetooth or USB trace, including the names and addresses of devices this computer saw. No firmware backup is sent."

export function App({version}: {version: string}) {
  const devices = devicesHere()
  const [selected, setSelected] = useState(devices[0].key)
  const [counts, setCounts] = useState<InstallCounts | null>(null)
  const [notice, setNotice] = useState<Notice | null>(null)
  const [confirmUpload, setConfirmUpload] = useState(false)
  const [uploading, setUploading] = useState(false)
  const {session, installed, cancelling, start, cancel, clear} = useSession(version)
  const device = devices.find(({key}) => key === selected) ?? devices[0]
  const busy = (session !== null && !session.outcome) || uploading

  useEffect(() => {
    fetchCounts()
      .then(setCounts)
      .catch((reason) => console.warn(`Install counts not loaded: ${reason}`))
  }, [])

  useEffect(() => {
    const stopListening = listen("close-blocked", () => setNotice(STILL_WORKING))
    return () => void stopListening.then((stop) => stop())
  }, [])

  const chooseBackup = async () =>
    open({
      title: "Choose flash-pass1.bin from an earlier session of this controller",
      defaultPath: await invoke<string>("backups_folder"),
      filters: [{name: "Flash backup", extensions: ["bin"]}],
    })

  const openBackups = () =>
    invoke("open_backups", {session: session?.output ?? null}).catch((reason) =>
      setNotice({title: "The backup folder did not open", message: `${reason}`}),
    )

  const uploadLogs = async () => {
    if (!session) return
    setConfirmUpload(false)
    setUploading(true)
    const {mode, output, transcript} = session
    try {
      const reportId = await invoke<string>("upload_logs", {
        request: {device: session.device, mode, output, transcript},
      })
      const copied = await navigator.clipboard.writeText(reportId).then(
        () => " It is copied to the clipboard.",
        () => "",
      )
      setNotice({title: "Logs uploaded", message: `Quote report ${reportId} when you ask for help.${copied}`})
    } catch (reason) {
      setNotice({title: "Upload failed", message: `${reason}`})
    } finally {
      setUploading(false)
    }
  }

  return (
    <div className="flex h-full">
      <Sidebar
        devices={devices}
        selected={device.key}
        version={version}
        busy={busy}
        onSelect={(key) => {
          if (key === selected) return
          setSelected(key)
          clear()
        }}
      />
      <DevicePage
        key={device.key}
        device={device}
        session={session}
        installed={installed[device.key]}
        counts={counts}
        cancelling={cancelling}
        uploading={uploading}
        onStart={(mode, backup) => void start(device, mode, backup)}
        onCancel={() => void cancel()}
        onDone={clear}
        onChooseBackup={chooseBackup}
        onOpenBackups={() => void openBackups()}
        onUploadLogs={() => setConfirmUpload(true)}
      />
      {confirmUpload && (
        <Dialog
          title="Upload logs?"
          paragraphs={[UPLOAD_CONTENTS]}
          confirmText="Upload logs"
          cancelText="Cancel"
          onConfirm={() => void uploadLogs()}
          onCancel={() => setConfirmUpload(false)}
        />
      )}
      {notice && (
        <Dialog title={notice.title} paragraphs={[notice.message]} confirmText="OK" onConfirm={() => setNotice(null)} />
      )}
    </div>
  )
}

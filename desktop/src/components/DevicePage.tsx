import {useState} from "react"

import {
  compatibilityOf,
  confirmationReason,
  flashButton,
  isLowRisk,
  type Compatibility,
  type InstallCounts,
} from "@/compatibility"
import {
  asksForPassword,
  checkMode,
  firmwareName,
  type Device,
  type FirmwareId,
  type Installed,
  type Mode,
} from "@/devices"
import {confirmation, WRITES, type Session} from "@/session"

import {FirmwareOption} from "./FirmwareOption"
import {FlashProgress} from "./FlashProgress"
import {InstalledCard} from "./InstalledCard"
import {Log} from "./Log"
import {Menu, type MenuItem} from "./Menu"
import {Button, Card, cornersAt, Dialog, Group} from "./ui"

const RISK_NOTE =
  "Warning: Flashing Glassly custom firmware carries risks and may make your device unusable. Proceed at your own risk. Glassly is not responsible for damage or other issues caused by flashing custom firmware."

interface Pending {
  mode: Mode
  name: string
  backup: string | null
  compatibility: Compatibility | null
}

export function DevicePage({
  device,
  session,
  installed,
  counts,
  cancelling,
  uploading,
  onStart,
  onCancel,
  onDone,
  onChooseBackup,
  onOpenBackups,
  onUploadLogs,
}: {
  device: Device
  session: Session | null
  installed: Installed | undefined
  counts: InstallCounts | null
  cancelling: boolean
  uploading: boolean
  onStart: (mode: Mode, backup: string | null) => void
  onCancel: () => void
  onDone: () => void
  onChooseBackup: () => Promise<string | null>
  onOpenBackups: () => void
  onUploadLogs: () => void
}) {
  const [selected, setSelected] = useState<FirmwareId>("glassly-cfw")
  const [pending, setPending] = useState<Pending | null>(null)

  const running = session !== null && !session.outcome
  const writing = running && WRITES.includes(session.mode)
  const firmware = device.firmware.find(({id}) => id === selected)
  const compatibility = firmware ? compatibilityOf(device, firmware, installed, counts) : null
  const name = firmware ? firmwareName(firmware) : ""
  const action = flashButton(compatibility, name)
  const readsWithCheck = checkMode(device)
  const showsDone = session?.outcome && !(session.mode === readsWithCheck && firmware)

  const choose = async () => {
    const backup = await onChooseBackup()
    if (backup) setPending({mode: "restore-backup", name: "", backup, compatibility: null})
  }

  const items: MenuItem[] = [
    ...(readsWithCheck === "backup" || !device.modes.includes("backup")
      ? []
      : [{text: "Back up only", disabled: running, onSelect: () => onStart("backup", null)}]),
    ...(device.modes.includes("restore-backup")
      ? [{text: "Put back this controller's backup…", disabled: running, onSelect: () => void choose()}]
      : []),
    ...(device.modes.includes("test")
      ? [{text: "Run CFW test suite", disabled: running, onSelect: () => onStart("test", null)}]
      : []),
    {text: "Open backup folder", onSelect: onOpenBackups},
    {text: "Upload logs…", disabled: running || uploading || !session?.output, onSelect: onUploadLogs},
  ]

  return (
    <main className="flex min-w-0 flex-1 flex-col">
      <header data-tauri-drag-region className="flex shrink-0 items-center justify-between px-8 pt-6 pb-3">
        <h1 className="pointer-events-none text-xl">{device.name}</h1>
        <Menu label="More" items={items} />
      </header>

      <div className="flex-1 overflow-y-auto px-8 pt-1 pb-6">
        <div className="mx-auto flex max-w-xl flex-col gap-6">
          <Group
            title={`Connected ${device.kind}`}
            action={
              <Button
                compact
                text={`Check ${device.kind}`}
                disabled={running}
                onClick={() => onStart(readsWithCheck, null)}
              />
            }>
            <InstalledCard installed={installed} reading={running && session.mode === readsWithCheck} />
          </Group>

          <Group title="Get it ready">
            <Card className="flex flex-col gap-3 py-4 text-sm">
              <ol className="flex flex-col gap-2">
                {device.steps.map((step, index) => (
                  <li key={step} className="flex gap-3">
                    <span className="w-4 shrink-0 text-muted-foreground">{index + 1}</span>
                    {step}
                  </li>
                ))}
              </ol>
              {(device.supported || device.tested) && (
                <p className="border-t border-border pt-3 text-xs text-muted-foreground">
                  {[device.supported, device.tested].filter(Boolean).join(" ")}
                </p>
              )}
            </Card>
          </Group>

          {device.firmware.length > 0 && (
            <Group title="Firmware to install">
              <div role="radiogroup" aria-label="Firmware to install" className="flex flex-col gap-2">
                {device.firmware.map((option, index) => (
                  <FirmwareOption
                    key={option.id}
                    device={device}
                    firmware={option}
                    compatibility={running ? null : compatibility}
                    corners={cornersAt(index, device.firmware.length)}
                    selected={option.id === selected}
                    disabled={running}
                    onSelect={() => {
                      setSelected(option.id)
                      onDone()
                    }}
                  />
                ))}
              </div>
              {!(isLowRisk(compatibility) && selected === "stock") && (
                <p className="pt-2 text-xs text-muted-foreground">{RISK_NOTE}</p>
              )}
            </Group>
          )}

          {session && <Log transcript={session.transcript} />}
        </div>
      </div>

      {(session || firmware) && (
        <footer className="shrink-0 border-t border-border px-8 py-4">
          <div className="mx-auto flex max-w-xl flex-col gap-3">
            {session && <FlashProgress session={session} />}
            {showsDone ? (
              <Button text="Done" preset="primary" onClick={onDone} />
            ) : (
              <div className="flex gap-3">
                {firmware && (!running || writing) && (
                  <Button
                    text={writing ? "Flashing firmware…" : action.text}
                    preset={action.preset}
                    disabled={running}
                    onClick={() =>
                      setPending({
                        mode: selected === "stock" ? "restore" : "install",
                        name,
                        backup: null,
                        compatibility,
                      })
                    }
                  />
                )}
                {running && (
                  <Button
                    text={cancelling ? "Cancelling if nothing was written…" : "Cancel"}
                    disabled={cancelling}
                    onClick={onCancel}
                  />
                )}
              </div>
            )}
          </div>
        </footer>
      )}

      {pending && (
        <Dialog
          {...confirmation(
            device,
            pending.mode,
            pending.name,
            confirmationReason(pending.compatibility, device),
            asksForPassword(device),
          )}
          confirmText="Flash firmware"
          cancelText="Cancel"
          destructive
          onCancel={() => setPending(null)}
          onConfirm={() => {
            setPending(null)
            onStart(pending.mode, pending.backup)
          }}
        />
      )}
    </main>
  )
}

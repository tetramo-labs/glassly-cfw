import type {Device, Kind} from "@/devices"
import {IMAGES} from "@/images"

import {UpdateNotice} from "./UpdateNotice"

const SECTIONS: [Kind, string][] = [
  ["controller", "Controllers"],
  ["glasses", "Glasses"],
  ["ring", "Rings"],
]

export function Sidebar({
  devices,
  selected,
  version,
  busy,
  onSelect,
}: {
  devices: Device[]
  selected: string
  version: string
  busy: boolean
  onSelect: (key: string) => void
}) {
  return (
    <nav className="flex w-60 shrink-0 flex-col border-r border-border bg-surface/50 dark:bg-black/15">
      <div data-tauri-drag-region className="h-12 shrink-0" />
      <div className="flex flex-1 flex-col gap-5 overflow-y-auto px-3 pb-3">
        {SECTIONS.map(([kind, title]) => {
          const members = devices.filter((device) => device.kind === kind)
          if (members.length === 0) return null
          return (
            <section key={kind} className="flex flex-col gap-1">
              <h2 className="px-2 pb-1 text-xs text-muted-foreground">{title}</h2>
              {members.map((device) => (
                <button
                  key={device.key}
                  type="button"
                  disabled={busy && device.key !== selected}
                  aria-current={device.key === selected}
                  onClick={() => onSelect(device.key)}
                  className={`flex items-center gap-3 rounded-xl px-2 py-1.5 text-left text-sm disabled:opacity-40 ${
                    device.key === selected
                      ? "bg-background font-medium shadow-card dark:bg-surface"
                      : "enabled:hover:bg-surface"
                  }`}>
                  <img
                    src={IMAGES[device.key]}
                    alt=""
                    className="h-9 w-12 rounded-lg object-contain px-0.5 dark:bg-white/25"
                  />
                  {device.name}
                </button>
              ))}
            </section>
          )
        })}
      </div>
      <div className="flex flex-col gap-2 p-4 text-xs text-muted-foreground">
        <UpdateNotice busy={busy} />
        <span>Glassly Flash Tool {version}</span>
      </div>
    </nav>
  )
}

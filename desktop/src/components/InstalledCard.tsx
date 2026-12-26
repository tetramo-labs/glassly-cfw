import {installedLabel, type Installed} from "@/devices"

import {Card} from "./ui"

export function InstalledCard({installed, reading}: {installed: Installed | undefined; reading: boolean}) {
  const {current, base} = installed ? installedLabel(installed) : {current: "Not checked yet", base: null}
  return (
    <Card>
      <Row label="Current firmware" value={reading && !installed ? "Checking…" : current} />
      {base && (
        <div className="border-t border-border">
          <Row label="Base firmware" value={base} />
        </div>
      )}
    </Card>
  )
}

function Row({label, value}: {label: string; value: string}) {
  return (
    <div className="flex items-center justify-between gap-4 py-4 text-sm">
      <span>{label}</span>
      <span className="font-medium">{value}</span>
    </div>
  )
}

import {IconAlertTriangle, IconCircle, IconCircleCheck, IconInfoCircle} from "@tabler/icons-react"

import {compatibilityMessage, isLowRisk, testResultsMessage, type Compatibility} from "@/compatibility"
import {firmwareName, firmwareVersionLabel, type Device, type Firmware} from "@/devices"

export function FirmwareOption({
  device,
  firmware,
  compatibility,
  corners,
  selected,
  disabled,
  onSelect,
}: {
  device: Device
  firmware: Firmware
  compatibility: Compatibility | null
  corners: string
  selected: boolean
  disabled: boolean
  onSelect: () => void
}) {
  const Tick = selected ? IconCircleCheck : IconCircle
  return (
    <button
      type="button"
      role="radio"
      aria-checked={selected}
      disabled={disabled}
      onClick={onSelect}
      className={`border-2 bg-card p-4 text-left shadow-card disabled:opacity-50 ${corners} ${
        selected ? "border-brand-secondary" : "border-card-edge"
      }`}>
      <div className="flex items-center gap-3">
        <div className="flex flex-1 flex-col gap-1">
          <span className="font-semibold">{firmwareName(firmware)}</span>
          <span className="text-xs text-muted-foreground">{firmwareVersionLabel(firmware)}</span>
        </div>
        <Tick size={24} className={selected ? "text-brand-secondary" : "text-muted-foreground"} />
      </div>
      {selected && compatibility && (
        <div className="mt-3 border-t border-border pt-3">
          <CompatibilityLine compatibility={compatibility} device={device} />
        </div>
      )}
    </button>
  )
}

function CompatibilityLine({compatibility, device}: {compatibility: Compatibility; device: Device}) {
  const {Icon, color} = lookOf(compatibility)
  const testResults = testResultsMessage(compatibility)
  return (
    <div className="flex items-start gap-2 text-sm">
      <Icon size={18} className={`mt-px shrink-0 ${color}`} />
      <div className="flex flex-col gap-1">
        <span>{compatibilityMessage(compatibility, device)}</span>
        {testResults && <span className="text-muted-foreground">{testResults}</span>}
      </div>
    </div>
  )
}

function lookOf(compatibility: Compatibility) {
  if (["current", "restore", "unchecked"].includes(compatibility.status)) {
    return {Icon: IconInfoCircle, color: "text-muted-foreground"}
  }
  return isLowRisk(compatibility)
    ? {Icon: IconCircleCheck, color: "text-good"}
    : {Icon: IconAlertTriangle, color: "text-caution"}
}

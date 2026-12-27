import registry from "@/devices.json"

export type FirmwareId = "glassly-cfw" | "stock"
export type Mode = "install" | "restore" | "backup" | "restore-backup" | "test" | "identify"
export type Kind = "glasses" | "controller" | "ring"

export interface Firmware {
  id: FirmwareId
  version: string
  revision: number | null
  note: string
  sha256: string
}

export interface Device {
  key: string
  name: string
  kind: Kind
  supported: string
  steps: string[]
  after_install: string
  after_restore: string
  after_backup: string
  after_test: string
  after_identify: string
  elevate: string[]
  tested: string
  firmware: Firmware[]
  modes: Mode[]
  platforms: string[]
}

export interface Installed {
  id: FirmwareId | "unknown"
  version: string | null
  revision: number | null
}

function currentPlatform(): string {
  if (/Mac/.test(navigator.userAgent)) return "darwin"
  return /Windows/.test(navigator.userAgent) ? "win32" : "linux"
}

export const DEVICES = registry as Device[]

export const SECTIONS: {kind: Kind; title: string}[] = [
  {kind: "glasses", title: "Glasses"},
  {kind: "ring", title: "Rings"},
  {kind: "controller", title: "Controllers"},
]

export const devicesHere = (platform = currentPlatform()) =>
  SECTIONS.flatMap(({kind}) => DEVICES.filter((device) => device.kind === kind && device.platforms.includes(platform)))

export const asksForPassword = (device: Device, platform = currentPlatform()) => device.elevate.includes(platform)

export const checkMode = (device: Device): Mode => (device.modes.includes("identify") ? "identify" : "backup")

export const cfwName = (revision: number | null) => (revision ? `Glassly CFW v${revision}` : "Glassly CFW")

export const firmwareName = (firmware: Firmware) =>
  firmware.id === "stock" ? "Stock firmware" : cfwName(firmware.revision)

export function firmwareVersionLabel({id, version, note}: Firmware) {
  if (!version) return note
  return id === "stock" ? `Version ${version}` : `Base firmware ${version}`
}

export function installedLabel({id, version, revision}: Installed) {
  if (id === "glassly-cfw") return {current: cfwName(revision), base: version}
  if (id === "stock") return {current: version ?? "Stock firmware", base: null}
  return {current: "Not recognized", base: null}
}

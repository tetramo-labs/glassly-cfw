import type {Device, Firmware, Installed} from "@/devices"

const COUNTS_URL = "https://raw.githubusercontent.com/tetramo-labs/glassly-cfw/main/firmware/compatibility.json"
const SCHEMA = 1

export interface InstallCount {
  sha256: string
  from: string
  installed: number
  failed: number
  good?: number
  bad?: number
}

export type InstallCounts = Record<string, InstallCount[]>

export interface Compatibility {
  status: "current" | "restore" | "verified" | "failed" | "unreported" | "unchecked" | "unknown"
  from: string
  installed: number
  failed: number
  good: number
  bad: number
}

const isRecord = (value: unknown): value is Record<string, unknown> =>
  typeof value === "object" && value !== null && !Array.isArray(value)
const isTally = (value: unknown) => Number.isSafeInteger(value) && (value as number) >= 0

const isCount = (value: unknown): value is InstallCount =>
  isRecord(value) &&
  typeof value.sha256 === "string" &&
  typeof value.from === "string" &&
  [value.installed, value.failed, value.good ?? 0, value.bad ?? 0].every(isTally)

export function parseCounts(json: unknown): InstallCounts {
  if (!isRecord(json) || json.schema !== SCHEMA || !isRecord(json.glasses)) {
    throw new Error("The firmware compatibility list has an unknown format.")
  }
  return Object.fromEntries(
    Object.entries(json.glasses).map(([model, entries]) => [
      model,
      Array.isArray(entries) ? entries.filter(isCount) : [],
    ]),
  )
}

export async function fetchCounts(): Promise<InstallCounts> {
  const response = await fetch(COUNTS_URL)
  if (!response.ok) throw new Error(`The firmware compatibility list answered HTTP ${response.status}.`)
  return parseCounts(await response.json())
}

const versionNumber = (version: string | null) => version?.match(/\d+(?:\.\d+)+/)?.[0]

function alreadyInstalled(firmware: Firmware, installed: Installed) {
  if (firmware.id !== installed.id) return false
  return firmware.id === "stock"
    ? firmware.version !== "" && firmware.version === installed.version
    : firmware.revision !== null && firmware.revision === installed.revision
}

export function compatibilityOf(
  device: Device,
  firmware: Firmware,
  installed: Installed | undefined,
  counts: InstallCounts | null,
): Compatibility | null {
  const from = installed?.id === "glassly-cfw" ? "glassly-cfw" : versionNumber(installed?.version ?? null)
  const plain = (status: Compatibility["status"]) => ({
    status,
    from: from ?? "",
    installed: 0,
    failed: 0,
    good: 0,
    bad: 0,
  })
  if (installed && alreadyInstalled(firmware, installed)) return plain("current")
  if (installed?.id === "glassly-cfw" && firmware.id === "stock") return plain("restore")
  if (!firmware.sha256) return null
  if (!installed) return plain("unchecked")
  if (!counts || !from) return plain("unknown")
  const entry = counts[device.name]?.find((count) => count.sha256 === firmware.sha256 && count.from === from)
  if (!entry || entry.installed + entry.failed === 0) return plain("unreported")
  const {installed: worked, failed, good = 0, bad = 0} = entry
  return {status: worked > 0 ? "verified" : "failed", from, installed: worked, failed, good, bad}
}

const testedBad = ({status, good, bad}: Compatibility) => status === "verified" && bad > good

export const isLowRisk = (compatibility: Compatibility | null) =>
  compatibility !== null &&
  ["current", "restore", "verified"].includes(compatibility.status) &&
  !testedBad(compatibility)

export const versionInstalled = ({from}: Compatibility) => (from === "glassly-cfw" ? "Glassly CFW" : from)

export function compatibilityMessage(compatibility: Compatibility, {kind}: Device): string {
  const {status, installed, failed} = compatibility
  const version = versionInstalled(compatibility)
  switch (status) {
    case "current":
      return `Your ${kind} ${kind === "glasses" ? "are" : "is"} already on this firmware`
    case "restore":
      return `This puts your ${kind} back on stock firmware`
    case "unchecked":
      return `Check your ${kind} to see whether this works on the current firmware`
    case "unknown":
      return `Couldn't check whether this works with your ${kind === "glasses" ? "glasses'" : `${kind}'s`} current firmware`
    case "unreported":
      return `Nobody has reported installing this on ${version} yet`
    case "failed":
      return `Not working on ${version} so far. Failed installs reported: ${failed}`
    case "verified":
      if (testedBad(compatibility)) {
        return `Others have installed this over ${version}, but most people who tested it afterwards reported problems.`
      }
      return `Works on ${version}. Installs reported: ${installed}${failed > 0 ? `, failed: ${failed}` : ""}`
  }
}

export const testResultsMessage = ({good, bad}: Compatibility) =>
  good + bad > 0 ? `Test results: ${good} good, ${bad} with problems` : null

export function flashButton(compatibility: Compatibility | null, name: string) {
  const untried = compatibility?.status === "unreported" || compatibility?.status === "failed"
  return {
    text: `${untried ? "Try" : "Flash"} ${name}`,
    preset: isLowRisk(compatibility) ? ("primary" as const) : ("destructive" as const),
  }
}

export function confirmationReason(compatibility: Compatibility | null, device: Device): string | null {
  if (!compatibility) return null
  const version = versionInstalled(compatibility)
  switch (compatibility.status) {
    case "current":
    case "restore":
      return `${compatibilityMessage(compatibility, device)}.`
    case "verified":
      return testedBad(compatibility)
        ? compatibilityMessage(compatibility, device)
        : `Others have installed this over ${version}.`
    case "unreported":
      return `Nobody has reported this working on ${version} yet. It may fail.`
    case "failed":
      return `People who tried this on ${version} reported that it failed. It may fail again.`
    default:
      return null
  }
}

import {checkMode, type Device, type Installed, type Mode} from "@/devices"

export type WorkerEvent =
  | {type: "log"; text: string}
  | {type: "status"; text: string}
  | {type: "progress"; done: number; total: number}
  | ({type: "installed"} & Installed)
  | {type: "result"; ok: boolean; cancelled?: boolean; message?: string}

export type SessionEvent =
  | {type: "worker"; event: WorkerEvent}
  | {type: "declined"}
  | {type: "failed"; message: string}
  | {type: "exited"; code: number; errors: string}

export type TranscriptLine = [timestamp: number, kind: "log" | "status", text: string]

export interface Outcome {
  tone: "good" | "bad" | "neutral"
  title: string
  detail: string
}

export interface Session {
  device: string
  mode: Mode
  output: string | null
  steps: string[]
  progress: number | null
  transcript: TranscriptLine[]
  result: Extract<WorkerEvent, {type: "result"}> | null
  outcome: Outcome | null
}

export const WRITES: Mode[] = ["install", "restore", "restore-backup"]

const DONE_TITLES: Record<Mode, string> = {
  "install": "Flash complete.",
  "restore": "Flash complete.",
  "restore-backup": "Backup restored.",
  "backup": "Backup complete.",
  "test": "CFW test suite passed.",
  "identify": "Check complete.",
}

export const newSession = (device: Device, mode: Mode, version: string, now: number): Session => ({
  device: device.key,
  mode,
  output: null,
  steps: ["Starting"],
  progress: null,
  transcript: [[now, "status", `${device.name}: ${mode} with Glassly Flash Tool ${version}`]],
  result: null,
  outcome: null,
})

function doneDetail(device: Device, mode: Mode) {
  switch (mode) {
    case "install":
      return device.after_install
    case "restore":
      return device.after_restore
    case "restore-backup":
      return "Unplug the controller and switch it off and on. It is back on the application from the backup."
    case "backup":
      return device.after_backup
    case "test":
      return device.after_test
    case "identify":
      return device.after_identify
  }
}

function outcomeOf(session: Session, event: Exclude<SessionEvent, {type: "worker"}>, device: Device): Outcome {
  const {result, mode} = session
  if (result?.ok) {
    const title = DONE_TITLES[mode === checkMode(device) ? "identify" : mode]
    return {tone: "good", title, detail: doneDetail(device, mode)}
  }
  if (result) {
    const title = result.cancelled ? "Cancelled" : mode === "test" ? "CFW test suite failed" : "Stopped"
    return {
      tone: result.cancelled ? "neutral" : "bad",
      title,
      detail: (result.message ?? "").replace(/^Cancelled\. /, ""),
    }
  }
  if (event.type === "declined") {
    return {
      tone: "neutral",
      title: "Administrator access was not granted",
      detail: "Nothing was written. Start again and enter your password when asked.",
    }
  }
  if (event.type === "failed") return {tone: "bad", title: "The flasher stopped", detail: event.message}
  return {
    tone: "bad",
    title: "The flasher stopped unexpectedly",
    detail: `Exit code ${event.code}. Keep the backup folder and upload the logs so this can be looked at.`,
  }
}

const withoutAdvice = (step: string) => step.replace(/\s*\([^()]*\)\s*(…?)$/, "$1")

function nextStep(steps: string[], text: string) {
  const [current, ...earlier] = [...steps].reverse()
  if (current === text) return steps
  const repeated = earlier.length > 0 && text.startsWith("Connecting") && current.startsWith("Connecting")
  if (current === "Starting" || repeated) return [...steps.slice(0, -1), text]
  return [...steps.slice(0, -1), withoutAdvice(current), text]
}

export function advance(session: Session, event: SessionEvent, device: Device, now: number): Session {
  if (event.type !== "worker") {
    const errors = event.type === "exited" && !session.result ? event.errors : ""
    const transcript: TranscriptLine[] = errors ? [...session.transcript, [now, "log", errors]] : session.transcript
    const steps = session.steps.map(withoutAdvice)
    return {...session, steps, transcript, progress: null, outcome: outcomeOf(session, event, device)}
  }
  const worker = event.event
  switch (worker.type) {
    case "log":
      return {...session, transcript: [...session.transcript, [now, "log", worker.text]]}
    case "status":
      return {...session, steps: nextStep(session.steps, worker.text), progress: null}
    case "progress":
      return {...session, progress: Math.min(1, worker.done / Math.max(worker.total, 1))}
    case "result":
      return {...session, result: worker}
    case "installed":
      return session
  }
}

export function confirmation(device: Device, mode: Mode, name: string, reason: string | null, password: boolean) {
  const glasses = device.kind === "glasses"
  const keep = glasses
    ? "Keep the glasses charged, switched on and close to this computer, and leave this window open until it finishes."
    : "Keep the cable connected and leave this window open until it finishes."
  return {
    title: mode === "restore-backup" ? "Put back this backup?" : `Flash ${name}?`,
    paragraphs: [
      reason,
      keep,
      password &&
        "You are asked for an administrator password first, because the tool talks to the controller over USB.",
      `A failed flash could leave the ${device.kind} unusable.`,
    ].filter((paragraph): paragraph is string => Boolean(paragraph)),
  }
}

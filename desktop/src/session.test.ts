import {expect, it} from "vitest"

import {DEVICES, type Device} from "@/devices"
import {advance, confirmation, newSession, type Session, type SessionEvent} from "@/session"

const deviceNamed = (key: string) => DEVICES.find((device) => device.key === key) as Device
const zero2 = deviceNamed("zero2")

const status = (text: string): SessionEvent => ({type: "worker", event: {type: "status", text}})
const exited: SessionEvent = {type: "exited", code: 1, errors: ""}

const play = (events: SessionEvent[], start: Session = newSession(zero2, "install", "0.3.0", 0)) =>
  events.reduce((session, event) => advance(session, event, zero2, 5), start)

it("lists finished steps without their advice and keeps the advice on the running one", () => {
  const session = play([
    status("Waiting for the controller in update mode (hold L + R, press Start, then plug in the cable)"),
    status("Erasing and writing firmware (keep the cable connected)"),
  ])
  expect(session.steps).toEqual([
    "Waiting for the controller in update mode",
    "Erasing and writing firmware (keep the cable connected)",
  ])
  expect(play([status("Verifying every byte")], session).steps).toEqual([
    "Waiting for the controller in update mode",
    "Erasing and writing firmware",
    "Verifying every byte",
  ])
})

it("shows a repeated connection attempt as one step", () => {
  const session = play([
    status("Looking for the glasses"),
    status("Connecting to the glasses (switch them on and keep them close)"),
    status("Connecting to the glasses again: timed out"),
    status("Connecting to the glasses again: refused"),
  ])
  expect(session.steps).toEqual(["Looking for the glasses", "Connecting to the glasses again: refused"])
})

it("restarts the progress bar for each step", () => {
  const session = play([status("Reading"), {type: "worker", event: {type: "progress", done: 3, total: 4}}])
  expect(session.progress).toBe(0.75)
  expect(play([status("Writing")], session).progress).toBeNull()
})

it("ends with what to do next after a finished install", () => {
  const session = play([
    {type: "worker", event: {type: "result", ok: true}},
    {type: "exited", code: 0, errors: ""},
  ])
  expect(session.outcome).toEqual({tone: "good", title: "Flash complete.", detail: zero2.after_install})
})

it("tells a refusal, a cancel, a dismissed password prompt and a crash apart", () => {
  const refused = play([{type: "worker", event: {type: "result", ok: false, message: "Wrong controller"}}, exited])
  expect(refused.outcome).toEqual({tone: "bad", title: "Stopped", detail: "Wrong controller"})
  const cancelled = play([
    {type: "worker", event: {type: "result", ok: false, cancelled: true, message: "Cancelled. Nothing was written."}},
    exited,
  ])
  expect(cancelled.outcome).toEqual({tone: "neutral", title: "Cancelled", detail: "Nothing was written."})
  expect(play([{type: "declined"}]).outcome?.title).toBe("Administrator access was not granted")
  const crashed = play([{type: "exited", code: 124, errors: "Traceback"}])
  expect(crashed.outcome?.detail).toContain("Exit code 124")
  expect(crashed.transcript.at(-1)).toEqual([5, "log", "Traceback"])
})

it("warns before every write and mentions the password only when one is asked", () => {
  const plain = confirmation(zero2, "install", "Glassly CFW", null, false)
  expect(plain.title).toBe("Flash Glassly CFW?")
  expect(plain.paragraphs.at(-1)).toBe("A failed flash could leave the controller unusable.")
  expect(plain.paragraphs.join(" ")).not.toContain("password")
  expect(confirmation(zero2, "install", "Glassly CFW", null, true).paragraphs.join(" ")).toContain("password")
})

it("calls reading a device without a separate check mode a check", () => {
  const memomind = deviceNamed("memomind")
  const finished = [{type: "worker", event: {type: "result", ok: true}}, exited] satisfies SessionEvent[]
  const session = finished.reduce<Session>(
    (current, event) => advance(current, event, memomind, 5),
    newSession(memomind, "backup", "0.3.0", 0),
  )
  expect(session.outcome?.title).toBe("Check complete.")
})

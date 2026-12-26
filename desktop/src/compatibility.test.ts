import {expect, it} from "vitest"

import {
  compatibilityMessage,
  compatibilityOf,
  confirmationReason,
  flashButton,
  isLowRisk,
  parseCounts,
  testResultsMessage,
  type InstallCount,
} from "@/compatibility"
import {DEVICES, installedLabel, type Device, type Installed} from "@/devices"

const memomind = DEVICES.find((device) => device.key === "memomind") as Device
const zero2 = DEVICES.find((device) => device.key === "zero2") as Device
const [cfw, stock] = memomind.firmware
const OFFICIAL: Installed = {id: "stock", version: "1.0.4.127", revision: null}

const judge = (count: Partial<InstallCount> | null, installed: Installed | undefined = OFFICIAL) =>
  compatibilityOf(memomind, cfw, installed, {
    "MemoMind One": count
      ? [{sha256: cfw.sha256, from: "1.0.4.127", installed: 0, failed: 0, good: 0, bad: 0, ...count}]
      : [],
  })

const describe = (compatibility: ReturnType<typeof judge>) =>
  compatibility && compatibilityMessage(compatibility, memomind)

it("says how many people installed it over the current version", () => {
  const works = judge({installed: 4, failed: 1, good: 2})
  expect(describe(works)).toBe("Works on 1.0.4.127. Installs reported: 4, failed: 1")
  expect(works && testResultsMessage(works)).toBe("Test results: 2 good, 0 with problems")
  expect(flashButton(works, "Glassly CFW v32")).toEqual({text: "Flash Glassly CFW v32", preset: "primary"})
})

it("offers a try when nobody made it work yet", () => {
  expect(describe(judge(null))).toBe("Nobody has reported installing this on 1.0.4.127 yet")
  expect(describe(judge({failed: 2}))).toBe("Not working on 1.0.4.127 so far. Failed installs reported: 2")
  expect(flashButton(judge(null), "Glassly CFW v32")).toEqual({text: "Try Glassly CFW v32", preset: "destructive"})
  expect(confirmationReason(judge(null), memomind)).toBe(
    "Nobody has reported this working on 1.0.4.127 yet. It may fail.",
  )
})

it("does not call it low risk when most tests went badly", () => {
  expect(isLowRisk(judge({installed: 3, good: 1, bad: 2}))).toBe(false)
})

it("asks for a check first, and admits when the counts are missing", () => {
  expect(compatibilityOf(memomind, cfw, undefined, {})?.status).toBe("unchecked")
  expect(compatibilityOf(memomind, cfw, OFFICIAL, null)?.status).toBe("unknown")
})

it("knows the installed firmware and the way back to stock", () => {
  const glassly: Installed = {id: "glassly-cfw", version: "1.0.3.127", revision: 32}
  expect(compatibilityOf(memomind, cfw, glassly, {})?.status).toBe("current")
  expect(compatibilityOf(memomind, stock, glassly, {})?.status).toBe("restore")
  expect(compatibilityOf(memomind, cfw, {...glassly, revision: 31}, {})?.status).toBe("unreported")
})

it("makes no claim for controllers, which have no install counts", () => {
  const [glassly, official] = zero2.firmware
  expect(compatibilityOf(zero2, glassly, {id: "stock", version: "1.08", revision: null}, {})).toBeNull()
  expect(compatibilityOf(zero2, official, {id: "stock", version: "1.08", revision: null}, {})?.status).toBe("current")
})

it("drops malformed counts and refuses an unknown list format", () => {
  const good = {sha256: "a", from: "1.0", installed: 1, failed: 0}
  expect(parseCounts({schema: 1, glasses: {"MemoMind One": [good, {...good, installed: -1}]}})).toEqual({
    "MemoMind One": [good],
  })
  expect(() => parseCounts({schema: 2, glasses: {}})).toThrow("unknown format")
})

it("names the installed firmware like the Glassly App", () => {
  expect(installedLabel({id: "glassly-cfw", version: "1.0.3.127", revision: 32})).toEqual({
    current: "Glassly CFW v32",
    base: "1.0.3.127",
  })
  expect(installedLabel(OFFICIAL)).toEqual({current: "1.0.4.127", base: null})
})

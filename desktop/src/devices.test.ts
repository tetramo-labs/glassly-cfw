import {expect, it} from "vitest"

import {devicesHere} from "@/devices"

it("lists controllers last and leaves out devices this computer can't flash", () => {
  expect(devicesHere("darwin").map(({key}) => key)).toEqual([
    "memomind",
    "halliday",
    "aizo-tm21",
    "zero2",
    "micro",
    "gamebrick",
    "ananke",
  ])
  expect(devicesHere("win32")[0].key).toBe("memomind")
  expect(devicesHere("win32").some(({key}) => key === "halliday")).toBe(false)
})

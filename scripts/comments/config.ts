export const notOurs = [
  "third_party/**",
  "projects/*/third_party/**",
  "projects/*/runtime/vendor/**",
  "projects/memomind-one/tests/g2_compat/upstream/**",
  "projects/rokid/{gradlew,gradlew.bat,gradle/**}",
]

const portable = "projects/{memomind-one,nimo}/runtime/portable"

export const generated = [
  "projects/even-g1/src/**",
  "projects/halliday-g2/module/firmware_marks.h",
  "projects/memomind-one/tests/g2_compat/{portable_algorithms/**,ported_*.c}",
  `${portable}/scene_{internal.h,assets.inc,shapes.inc,cache.inc}`,
  `${portable}/tests/**/*_host_test.c`,
]

export const evidence = ["projects/*/analysis/**", "projects/*/docs/evidence/**"]

export const externals = [
  "Ananke firmware",
  "AppImage",
  "Bluetrum SDK",
  "Even G1 firmware",
  "Even G2 firmware",
  "Gamebrick firmware",
  "Halliday firmware",
  "LVGL",
  "MemoMind firmware",
  "NIMO firmware",
  "RayNeo firmware",
  "Rokid firmware",
  "Unicorn",
  "Windows",
  "clang",
  "macOS",
]

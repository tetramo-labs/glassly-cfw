import {resolve} from "node:path"

import tailwindcss from "@tailwindcss/vite"
import react from "@vitejs/plugin-react"
import {defineConfig} from "vitest/config"

export default defineConfig({
  plugins: [react(), tailwindcss()],
  clearScreen: false,
  resolve: {alias: {"@": resolve(import.meta.dirname, "src")}},
  server: {port: 1430, strictPort: true},
  build: {target: "safari15"},
  test: {environment: "node"},
})

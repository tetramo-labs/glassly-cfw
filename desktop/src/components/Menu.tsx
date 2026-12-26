import {IconDots} from "@tabler/icons-react"
import {useEffect, useRef, useState} from "react"

export interface MenuItem {
  text: string
  disabled?: boolean
  onSelect: () => void
}

export function Menu({label, items}: {label: string; items: MenuItem[]}) {
  const [open, setOpen] = useState(false)
  const root = useRef<HTMLDivElement>(null)

  useEffect(() => {
    if (!open) return
    const closeOutside = (event: PointerEvent) => {
      if (!root.current?.contains(event.target as Node)) setOpen(false)
    }
    const closeOnEscape = (event: KeyboardEvent) => {
      if (event.key === "Escape") setOpen(false)
    }
    window.addEventListener("pointerdown", closeOutside)
    window.addEventListener("keydown", closeOnEscape)
    return () => {
      window.removeEventListener("pointerdown", closeOutside)
      window.removeEventListener("keydown", closeOnEscape)
    }
  }, [open])

  return (
    <div ref={root} className="relative">
      <button
        type="button"
        aria-label={label}
        aria-haspopup="menu"
        aria-expanded={open}
        onClick={() => setOpen(!open)}
        className="flex size-10 items-center justify-center rounded-full border border-card-edge bg-card shadow-card hover:bg-surface">
        <IconDots size={20} />
      </button>
      {open && (
        <div
          role="menu"
          className="absolute right-0 z-10 mt-2 flex w-64 flex-col rounded-2xl border border-card-edge bg-background p-1.5 shadow-xl dark:bg-surface">
          {items.map(({text, disabled, onSelect}) => (
            <button
              key={text}
              type="button"
              role="menuitem"
              disabled={disabled}
              onClick={() => {
                setOpen(false)
                onSelect()
              }}
              className="rounded-xl px-3 py-2 text-left text-sm enabled:hover:bg-surface disabled:opacity-40 dark:enabled:hover:bg-background">
              {text}
            </button>
          ))}
        </div>
      )}
    </div>
  )
}

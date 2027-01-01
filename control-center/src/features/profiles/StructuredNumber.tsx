import { useState } from "react";

interface StructuredNumberProps {
  value: number | null;
  bounds: { min: number; max: number };
  label?: string;
  placeholder?: string;
  onChange?: (value: number | null) => void;
  onCommit?: (value: number) => void;
}

export function StructuredNumber({ value, bounds, label, placeholder, onChange, onCommit }: StructuredNumberProps) {
  const [draft, setDraft] = useState<string | null>(null);
  return (
    <input
      aria-label={label}
      max={bounds.max}
      min={bounds.min}
      onChange={({ target }) => {
        setDraft(target.value);
        if (target.validity.valid) onChange?.(target.value === "" ? null : target.valueAsNumber);
      }}
      onBlur={({ target }) => {
        setDraft(null);
        if (draft !== null && target.validity.valid) onCommit?.(Number(target.value));
      }}
      placeholder={placeholder}
      type="number"
      value={draft ?? value ?? ""}
    />
  );
}

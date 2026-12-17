# Engine memory warning: user spec (2026-12-17)

User's words: "ok so measure the card's free memory and make the engine selection in red when an engine will not work due to memory?"

Context given to the user just before: on smaller cards (e.g. 10 GB) some engines will not fit at some shot sizes (BiM-VFI at 4K needs about 18 GB; GIMM-VFI at 4K about 5.5-8.9 GB), and the approved plan decides motion size and tiling from frame size only.

Answers (AskUserQuestion, 2026-12-17):
- Where red: "Docks red + note". Dock engine lists show the entry in red. The effect/node menu keeps plain names, but picking a red engine shows a short "not enough graphics memory" line in the status.
- Red = block?: "Allow, warn only". You can still pick it; if it really runs out you get the out-of-memory error as now.
- When measured: "Dock open + shot change". Checked when the dock opens, when the selected shot/layer/node changes, and right before Analyse or Render starts.

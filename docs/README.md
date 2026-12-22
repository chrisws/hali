# Hali Documentation

This directory contains the consolidated design and planning documents for
the Hali project. Each document synthesises notes from scattered planning
files into a cohesive reference.

## Index

| Document | Topic |
|----------|-------|
| [architecture.md](architecture.md) | Engine abstraction, backend factory, type system |
| [basalt-backend.md](basalt-backend.md) | Basalt CUDA NVFP4 backend assessment and integration |
| [performance.md](performance.md) | MTP tuning, CUDA graphs, KV compaction, context pruning, bottleneck audit |
| [kv-cache-compaction.md](kv-cache-compaction.md) | Attention-guided KV cache eviction design |
| [context-pruning.md](context-pruning.md) | Multi-level proactive context pruning |
| [mcp-server.md](mcp-server.md) | MCP server: expose hali tools to external agents |
| [failsafe-auto-continue.md](failsafe-auto-continue.md) | Auto-continue after unexpected KV flush |
| [session-save.md](session-save.md) | `/session` structured save command |
| [structured-output.md](structured-output.md) | Multi-strategy LLM output parsing |
| [build.md](build.md) | TOOL:BUILD design and safety model |
| [cuda-graphs.md](cuda-graphs.md) | CUDA graph capture for decode loop |
| [suffix-drafting.md](suffix-drafting.md) | N-gram suffix drafter as MTP fallback |
| [prime-agent-adaptation.md](prime-agent-adaptation.md) | Prime-agent features adapted to hali |
| [tools.md](tools.md) | BUILD, SEARCH, MCP server, structured output, session save |
| [security.md](security.md) | Security audit findings, fix plan, unit test specs |
| [tui.md](tui.md) | TUI popup design, theming, markdown tables |
| [configuration.md](configuration.md) | Config structure, sub-sections, logging, MCP, audio defaults |
| [conversation-state.md](conversation-state.md) | State invariants, failsafe auto-continue, session management |
| [audio.md](audio.md) | Audio integration (miniaudio), TTS, multi-track |

## Conventions

- Documents are organised by subsystem, not by date.
- Status markers: **Implemented**, **Planned**, **Investigated**.
- Cross-references use relative links between docs.
- Source planning files live in `.hali/plans/`, `plans/`, and `scratch/`.
  These docs are the curated, consolidated view.
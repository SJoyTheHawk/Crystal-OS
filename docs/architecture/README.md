# Dual-mode and card reader architecture

Start with [Quick Start for Implementation](QUICK_START_FOR_IMPLEMENTATION.md).

| Document | Role |
| --- | --- |
| [Revised plan](DUAL_MODE_REVISED_PLAN.md) | Active kiosk and card reader work queue and exit criteria |
| [Kiosk operation](KIOSK_MODE_OPERATION.md) | Current kiosk input and restricted recovery behavior |
| [Implementation status](IMPLEMENTATION_STATUS.md) | Current progress, verification and next tasks |
| [System architecture](DUAL_MODE_SYSTEM_ARCHITECTURE.md) | Deployment contract and earlier phase/device evidence; restored original is historical |
| [Code guide](DUAL_MODE_CODE_GUIDE.md) | Current source boundaries; restored original examples are historical |
| [Design guide](DUAL_MODE_DESIGN_GUIDE.md) | Personal/kiosk interaction and maintenance requirements |
| [Requirements reconciliation](DUAL_MODE_REQUIREMENTS_RECONCILIATION.md) | Disposition of the original dual-mode requirements |
| [Audit findings](CODEBASE_AUDIT_FINDINGS.md) | Earlier API audit; read its dated correction first |
| [Card reader development plan](CARD_READER_DEVELOPMENT_PLAN.md) | Migration scope and sequencing |
| [Card reader code guide](CARD_READER_CODE_GUIDE.md) | Proposed service structures and porting patterns |
| [Card reader design guide](CARD_READER_DESIGN_GUIDE.md) | Reader UI requirements |

The revised plan uses Phase 1.1 for kiosk startup and Phase 5.1 for the reader
skeleton. The system architecture's earlier seven-phase tracker uses different
numbers; retain its evidence without treating the two numbering schemes as
interchangeable.

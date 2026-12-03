# ChronoPulse v13.0 — Visible Tabs

This update adds **Visible Tabs** after **Positions** under Settings / Advanced.
The twelve requested optional analysis tabs can be shown or hidden with
persistent application-wide checkboxes, and **Show All** restores the default.

Polar Display is deliberately excluded and remains controlled by the active
saved Watch Record's Movement Type. ISO Display is included as a normal global
visibility choice.

The implementation keeps tab pages alive while hidden, avoids numeric tab-index
assumptions, blocks changes throughout a measurement session, and includes both
a focused Qt widget test and a source-level integration verifier.

# ChronoPulse v15.2

ISO Display is now the final main display tab, immediately after Reg Pins.
The ending tab sequence is **Dial Trace → Total Trace → Reg Pins → ISO Display**.
Settings / Advanced > Visible Tabs uses the same order.

Only tab registration order changes. Existing stable visibility preference keys,
widget identities, tooltips and signal connections are retained. Saved visibility
choices therefore continue to apply to their original tabs. Version metadata is
updated through ChronoPulseVersion to 15.2.

Validation: the existing Visible Tabs integration verifier passes; the main tab
creation order and matching settings order were checked directly. No native
platform build or GUI run was performed for this tab-order-only change.

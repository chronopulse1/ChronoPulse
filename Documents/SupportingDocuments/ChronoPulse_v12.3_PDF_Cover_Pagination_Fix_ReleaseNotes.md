# ChronoPulse v12.3 PDF cover pagination fix

## Summary

Corrected a Qt rich-text pagination defect that could generate a first PDF page
containing only the ChronoPulse logo while moving the rest of the cover onto
page 2.

## Cause

The cover previously placed `page-break-after` on an outer `div`. Qt flattens
nested rich-text blocks while importing HTML, so that break could be attached
to the first child block - the logo paragraph - instead of the end of the
cover.

## Correction

- Removed the unreliable page break from the outer cover container.
- Added `page-break-before` to the detailed report's first heading, which maps
  directly to a single Qt text block.
- The logo, title, watch identity, metrics, status, and report details now
  remain together on page 1.
- The detailed report begins on page 2, and existing `Page X of Y` numbering
  continues to include the cover.

## Verification

The PDF report contract rejects the old outer-cover break and requires the new
first-heading pagination anchor. The supplied failing PDF was also rendered and
inspected to confirm that the original output placed only the logo on page 1.

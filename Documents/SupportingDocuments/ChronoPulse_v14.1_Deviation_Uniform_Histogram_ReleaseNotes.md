# ChronoPulse v14.1 Deviation Uniform Histogram Release Notes

Deviation histograms now render every aggregated bar with one nominal width,
including the final partial group. Bar heights still conserve every source-bin
count, and in/out-of-one-sigma coloring remains distinct. The live display and
PDF Deviation chart use the same Qt-independent display model.

`DeviationNumericalTests.cpp` and
`Tools/verify_deviation_correctness.py` verify uniform width and count
preservation. The source histogram resolution, exact statistics, database
schema, and stored measurements are unchanged.

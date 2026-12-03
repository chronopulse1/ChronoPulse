# Calibration statistical interval and authoritative allowance

ChronoPulse reports a Student's t 95% interval for the robust whole-run sample-rate slope. Degrees of freedom use the Kish effective observation count after delay and robust weighting, minus fitted endpoint intercepts and the shared slope parameter.

The statistical interval is not the only operational allowance. The authoritative calibration allowance is:

```text
max(statistical 95% interval, Internet path allowance)
```

Temporal segment variation and provider-specific slope comparison are retained as diagnostics. They are not merged into the authoritative allowance because Qt application-delivery timing is not guaranteed to be a hardware capture timestamp on every backend, and all providers share that same audio timeline.

The explicit calibration grade is authoritative. The legacy 0-100 score is normalized into the corresponding grade band for compatibility.

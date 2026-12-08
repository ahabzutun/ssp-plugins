Veya tunings
============

Scala .scl files: put your own here too, then pick them in Veya's TUNINGS screen (right shift).
Veya pulls partials toward the nearest degree, in every period (octave, tritave, ...).

Where a tuning sits: Veya puts degree 0 on the Root knob (in the C4 octave) - unless a .kbm file of
the same name lies next to the .scl (e.g. my-scale.scl + my-scale.kbm). Then the .kbm's reference
note and frequency say where it sits, and degrees its mapping leaves out ('x') are not used.

Format: https://www.huygens-fokker.org/scala/scl_format.html
A big library of .scl files: https://www.huygens-fokker.org/docs/scales.zip
scripts/deploy.sh replaces the files of these names; files of other names are left alone.

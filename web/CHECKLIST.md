<!--
  Author:        David Gilinsky
  File:          web/CHECKLIST.md
  Purpose:       What to try by hand in a browser after changing the review
                 pages, since their behavior there has no automatic test.
  Created:       2026-12-14
  Last Modified: 2026-12-14
  Version:       0.1.0
  License:       GPL-3.0-or-later
-->

# Trying the review pages by hand

The automatic tests cover the server: what each path answers, who may ask,
and that the pages' files are given out and nothing else. What a page does
in a browser is tried by hand, with at least 1 real night on record. Run
`objectica serve` and open the address it prints.

## Nights

- Every recorded night is listed, newest first.
- A night with no known objects measured shows dashes, not zeros.
- With nothing on record the page says so and names the command to run.

## A night

- The 6 figures at the top agree with `objectica night --list`.
- Objects are listed brightest predicted first; a row's link and the row
  itself both open the object.
- A frame that was not solved shows the reason in its row.

## An object

- Pictures load and the count reaches the number of frames; the loading
  notice goes away.
- Play blinks the frames; Pause stops. The space bar does the same, and
  the left and right arrows step 1 frame, when no control has the focus.
- With "Stars stay still" the stars do not move between frames and the
  object does. On a night in which the mount changed sides this still
  holds.
- With "Object stays still" the object stays at the middle.
- The circle sits where the object was predicted and the cross where it
  was measured; each of the 4 kinds of mark can be switched on and off.
- Zoom, brightness, contrast and inversion change the picture and not the
  marks' places.
- The frame slider, the plot's line and the highlighted row of the table
  all follow the frame shown; choosing a row shows that frame.
- A frame whose file is gone shows a blank square, and the others still
  blink.

## Everywhere

- The browser's console shows no error and no refusal under the pages'
  content policy.
- Every control can be reached and used with the keyboard alone, and shows
  where the focus is.
- At a window 1000 pixels wide or less the object page's 2 columns become
  1.
- An address with an id that is on no record says what could not be shown
  and offers the way back.

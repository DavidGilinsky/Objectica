<!--
  Author:        David Gilinsky
  File:          web/CHECKLIST.md
  Purpose:       What to try by hand in a browser after changing the review
                 pages, since their behavior there has no automatic test.
  Created:       2026-12-14
  Last Modified: 2026-12-18
  Version:       0.2.0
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

## Signed in

Make a user first: `objectica user add <name>`.

- A wrong name or password says so and signs nobody in; the right ones
  show "Signed in as" in the header on every view.
- On an object's page, Accept and Reject with a note show the decision,
  who made it and the note; Clear takes it back.
- The buttons on a position's row do the same for that position without
  the pictures loading again; `a` and `x` decide the position shown.
- A night's list of objects shows each decision.
- Signed out, the buttons are gone and the page says to sign in.
- After Sign out, the browser's back button does not bring the buttons
  back to life: a decision then is refused.
- A decision appearing in a row moves no other column: found or not found,
  the residuals and the rest stay where they were, with no sideways scroll
  at a window 1300 pixels wide or more.
- "Accept the night" changes the panel and leaves every row's own decision
  as it was; a row's buttons change that row and leave the panel as it was.

## Reports

- Signed out, the Reports page lists the reports and says to sign in to
  build one.
- With no night accepted, Build a report says there is nothing to report.
- With nights accepted, it opens the new report's page: its state, both
  layers of checking, what was left out, its positions and its text.
- "As an observatory code application" adds each object's standing toward
  the 10 needed.
- A report's row in the list, and the row itself, both open it.

## Approval and sending

Try these only against a stand-in receiver (`mpc.submit_test_root` set to
an address on this machine), never against the MPC without meaning to.

- A report that is not valid says why it cannot be sent and offers no
  button.
- A valid report, signed in, offers "Approve for the test endpoint";
  approving shows the approval in a table and changes the button to
  "Send to the MPC's test endpoint".
- Sending shows a row with the outcome, the status, the submission ID and
  what came back.
- Rejecting 1 of the report's positions afterward makes the report's page
  say it cannot be sent and why.
- Signed out, the page says to sign in and offers no button.

## The live endpoint

Never try these against the MPC. Set all 3 of `mpc.submit_test_root`,
`mpc.submit_live_root` and `mpc.submission_status_url` to a stand-in on
this machine first; `serve` says at start that reports go to a stand-in.

- The Reports page says live submission is off. Signed out, it offers no
  switch; signed in, the switch turns it on and the page says so.
- With it off, a report's page offers only the test endpoint.
- With it on, a report the test endpoint has not received says that is
  needed first and offers no live approval.
- After the test endpoint has it: "Approve for the LIVE endpoint", then a
  send button that stays disabled until the box naming the report is
  ticked.
- After a live sending that was received, the page says the report was
  sent and offers neither approval nor sending again.
- "Ask the MPC" on a live submission adds what was answered beside it; a
  second press within a minute is refused with the reason.
- Turning live submission off again leaves the record of what was sent
  and takes the live buttons away.
- An approval or a sending made against a stand-in says so in its row,
  and an approval given for another address than sendings go to now
  shows "Counts now: no".

## Settings and data

- "Settings and data" in the header opens the page. It lists the outside
  services with where each is changed, and shows a contact address only
  as set or not set.
- Every data set is listed with each file's state, size and date.
- Signed out, there is no fetch button and the page says to sign in.
- Signed in, "Fetch <set>" first states each file's size and where it
  comes from, and says so when a contact address would be sent; nothing
  is fetched until "Fetch now".
- While a fetch runs the line above the sets shows the file, the
  percentage and the bytes, the other fetch buttons are disabled, and
  the table shows the file installed when it ends.
- Leaving the page and coming back during a fetch shows it still running.

## Annotation

- "names" takes the labels away and brings them back; "with V and
  motion" adds the predicted V and the motion to each.
- "other known objects" set to a V leaves fainter ones unmarked, never
  the page's own object.
- The underlined label of another object opens that object's page.
- "Save this view" downloads a PNG of the frame shown, at the zoom
  chosen, with the marks and labels that are switched on and the
  brightness, contrast and inversion as set.

## From another machine on the LAN

Run `objectica serve --bind 0.0.0.0` and open 1 of the https addresses it
prints from another computer or a phone.

- The browser warns about the certificate once; the fingerprint it shows
  is the one `serve` printed.
- Signed out, the page says to sign in and shows nothing on record.
- Signing in shows the view asked for, and the version appears in the
  footer.
- Pictures, blinking and every page work as they do on the machine
  itself.
- Signing out shows the sign-in notice again on the next page opened.

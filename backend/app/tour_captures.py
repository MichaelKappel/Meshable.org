"""Recorded synthetic terminal frames; regenerate with tools/check_tour.py."""
CAPTURES = (('home',
  'Home and network selection',
  'The home view exposes the network, inbox, power, storage and timer controls.',
  '/docs/getting-started',
  'home\nframe',
  'meshable. | Energy Saver OFF | Offline\n'
  'Battery 50% | MT:0 MC:0 In:0\n'
  '> Networks\n'
  '  Compose Meshtastic\n'
  '  Compose MeshCore\n'
  '  Inbox | Unread MT:0 MC:0\n'
  '  Power\n'
  '  Diagnostics\n'
  '  Settings\n'
  '  SD workspace\n'
  '  Countdown timer\n'
  '  Energy Saver: OFF (select to enable)\n'
  'Messaging + message alerts independent of display\n'
  'Energy Saver OFF | Screen on'),
 ('review',
  'Review a message',
  'Review the exact destination and message before queueing. Nothing is sent in this example.',
  '/docs/messaging#compose',
  'compose mt\nto demo-peer\ntext Hello from Meshable\nreview\nframe',
  'meshable. | Energy Saver OFF | Offline\n'
  'Battery 50% | MT:0 MC:0 In:0\n'
  'Review before queueing | Meshtastic | Wire limit unknown\n'
  'Destination (9/80 bytes RAM)\n'
  'demo-peer\n'
  '\n'
  'Message (19/160 bytes RAM)\n'
  'Hello from Meshable\n'
  '\n'
  '\n'
  'Confirm queues only; Back edits\n'
  'Discard: review removal | Save draft shortcut\n'
  'Messaging + message alerts independent of display\n'
  'Energy Saver OFF | Screen on'),
 ('inbox',
  'Browse your inbox',
  'Synthetic messages from both networks retain separate unread counts and unverified sender '
  'status.',
  '/docs/messaging#inbox',
  'receive mt demo-peer Hello\nreceive mc other Field check\ninbox\nframe',
  'meshable. | Energy Saver OFF | Offline\n'
  'Battery 50% | MT:0 MC:0 In:2\n'
  'Inbox | 1/2 matches | Type to filter\n'
  'All | Find: \n'
  'Meshtastic | Sender unverified\n'
  'demo-peer\n'
  '\n'
  'Hello\n'
  '\n'
  '\n'
  'Confirm: sender view | Select reply | Dismiss: actions\n'
  'Unread | Unread MT:1 MC:1 (RAM)\n'
  'Save draft key: review copy to RAM history\n'
  'Energy Saver OFF | Screen on'),
 ('draft',
  'Pause and resume a draft',
  'An unfinished draft stays in RAM while the rest of the home view remains accessible.',
  '/docs/messaging#pause-draft',
  'compose mc\nto demo-peer\ntext Keep this draft\nback\nframe',
  'meshable. | Energy Saver OFF | Offline\n'
  'Battery 50% | MT:0 MC:0 In:0\n'
  '  Networks\n'
  '  Compose Meshtastic (resume draft first)\n'
  '  Compose MeshCore (resume draft first)\n'
  '  Inbox | Unread MT:0 MC:0\n'
  '  Power\n'
  '  Diagnostics\n'
  '  Settings\n'
  '  SD workspace (resume draft first)\n'
  '  Countdown timer\n'
  '  Energy Saver: OFF (select to enable)\n'
  '> Resume MeshCore draft (RAM)\n'
  'Energy Saver OFF | Screen on'),
 ('saver',
  'Messaging-first Energy Saver',
  'The simulator receives a synthetic message with the screen off and displays its unread count '
  'after wake.',
  '/docs/controls#saver',
  'home\nsaver\nscreen-off\nreceive mt demo-peer Still here\ntick\nwake\nframe',
  'meshable. | ENERGY SAVER ON | Offline\n'
  'Battery 50% | MT:0 MC:0 In:1\n'
  '> Networks\n'
  '  Compose Meshtastic\n'
  '  Compose MeshCore\n'
  '  Inbox | Unread MT:1 MC:0\n'
  '  Power\n'
  '  Diagnostics\n'
  '  Settings\n'
  '  SD workspace\n'
  '  Countdown timer\n'
  '  Energy Saver: ON (select to disable)\n'
  'Messaging + message alerts independent of display\n'
  'ENERGY SAVER ON | Screen on'),
 ('timer',
  'Countdown timer',
  'A local RAM-only countdown with independent mute and screen-off continuity. Not a safety alarm.',
  '/docs/controls#timer',
  'timer\nframe',
  'meshable. | Energy Saver OFF | Offline\n'
  'Battery 50% | MT:0 MC:0 In:0\n'
  'Countdown | RAM only | Not a safety alarm\n'
  '\n'
  '> 1 minute\n'
  '\n'
  'Wheel: duration | Select: start\n'
  '\n'
  'Screen off / Saver do not stop the timer\n'
  'Mute independent | No restart recovery\n'
  '\n'
  'Saver shortcut: toggle | Screen off: shortcut\n'
  'Messaging + message alerts independent of display\n'
  'Energy Saver OFF | Screen on'))
LESSON_CAPTURES = (('tx-hold',
  'Hold outgoing queues without disconnecting',
  '/docs/messaging#tx-hold',
  (('Queue and hold a message',
    'networks\n'
    'mc\n'
    'compose mc\n'
    'to peer\n'
    'text Held example\n'
    'review\n'
    'confirm\n'
    'outbox\n'
    'type p\n'
    'pump\n'
    'frame',
    'TX HOLD blocks new application admission on both networks; no attempt was made.',
    'meshable. | Energy Saver OFF | MeshCore | TX HOLD\n'
    'Battery 50% | MT:0 MC:1 In:0\n'
    'Queued outbox | 1/1 | RAM only\n'
    '#1 MeshCore | Not submitted\n'
    'peer\n'
    '\n'
    'Held example\n'
    '\n'
    '\n'
    'Select reviews cancellation; wheel browses\n'
    'Dismiss: review move to draft\n'
    'P: review resume | R: results\n'
    'Last attempt: none this session\n'
    'Energy Saver OFF | Screen on'),
   ('Receive while held and screen off',
    'screen-off\nreceive mc peer Incoming while held\ntick\nwake\nframe',
    'The hold remains and the incoming message is retained; no radio proof.',
    'meshable. | Energy Saver OFF | MeshCore | TX HOLD\n'
    'Battery 50% | MT:0 MC:1 In:1\n'
    'Queued outbox | 1/1 | RAM only\n'
    '#1 MeshCore | Not submitted\n'
    'peer\n'
    '\n'
    'Held example\n'
    '\n'
    '\n'
    'Select reviews cancellation; wheel browses\n'
    'Dismiss: review move to draft\n'
    'P: review resume | R: results\n'
    'Last attempt: none this session\n'
    'Energy Saver OFF | Screen on'),
   ('Open the resume review',
    'type p\nframe',
    'Keep held is selected first. Both queue counts and the active network are visible.',
    'meshable. | Energy Saver OFF | MeshCore | TX HOLD\n'
    'Battery 50% | MT:0 MC:1 In:1\n'
    'Resume outgoing queue on both networks?\n'
    'Review current queue and network\n'
    'Queued MT:0 MC:1 | RAM only\n'
    'Active: MeshCore\n'
    'Active queue may submit on the next tick\n'
    'Other queue may submit when its network is active\n'
    '\n'
    'Keep held (safe)\n'
    'Resume both queues\n'
    '\n'
    'No resend of retired IDs; no delivery promise\n'
    'Energy Saver OFF | Screen on'),
   ('Explicitly resume and inspect result',
    'next\nselect\npump\ntype r\nframe',
    'Only the queued ID is submitted to the synthetic adapter; acceptance is not delivery.',
    'meshable. | Energy Saver OFF | MeshCore\n'
    'Battery 50% | MT:0 MC:0 In:1\n'
    'TX results | 1/1 | RAM only\n'
    '#1 MeshCore\n'
    'Adapter accepted; delivery unknown\n'
    '\n'
    'Busy deferrals: 0\n'
    '\n'
    'Older results omitted: 0\n'
    'No destination or body retained here\n'
    'Wheel: browse | Back: queued outbox\n'
    'Control Center: view network filter\n'
    'Read only; no ACK or resend action\n'
    'Energy Saver OFF | Screen on')),
  'Does TX HOLD guarantee radio silence?',
  'No. It only stops new application queue admission.',
  'Yes. It stops all adapter traffic.'),
 ('tx-results',
  'Understand local send results',
  '/docs/messaging#tx-results',
  (('Queue a synthetic message',
    'networks\nmc\ncompose mc\nto peer\ntext Example\nreview\nconfirm\noutbox\nframe',
    'The local ID is not a radio delivery receipt.',
    'meshable. | Energy Saver OFF | MeshCore\n'
    'Battery 50% | MT:0 MC:1 In:0\n'
    'Queued outbox | 1/1 | RAM only\n'
    '#1 MeshCore | Not submitted\n'
    'peer\n'
    '\n'
    'Example\n'
    '\n'
    '\n'
    'Select reviews cancellation; wheel browses\n'
    'Dismiss: review move to draft\n'
    'P: hold TX | R: results\n'
    'Last attempt: none this session\n'
    'Energy Saver OFF | Screen on'),
   ('Observe a busy deferral',
    'tx-busy mc\npump\nframe',
    'The item remains queued; no acceptance occurred.',
    'meshable. | Energy Saver OFF | MeshCore\n'
    'Battery 50% | MT:0 MC:1 In:0\n'
    'Queued outbox | 1/1 | RAM only\n'
    '#1 MeshCore | Not submitted\n'
    'peer\n'
    '\n'
    'Example\n'
    '\n'
    '\n'
    'Select reviews cancellation; wheel browses\n'
    'Dismiss: review move to draft\n'
    'Busy deferrals: 1 | R: results | P: hold\n'
    'Last attempt #1: deferred; not accepted\n'
    'Energy Saver OFF | Screen on'),
   ('Inspect local acceptance',
    'pump\ntype r\nframe',
    'Adapter acceptance does not prove RF delivery.',
    'meshable. | Energy Saver OFF | MeshCore\n'
    'Battery 50% | MT:0 MC:0 In:0\n'
    'TX results | 1/1 | RAM only\n'
    '#1 MeshCore\n'
    'Adapter accepted; delivery unknown\n'
    '\n'
    'Busy deferrals: 1\n'
    '\n'
    'Older results omitted: 0\n'
    'No destination or body retained here\n'
    'Wheel: browse | Back: queued outbox\n'
    'Control Center: view network filter\n'
    'Read only; no ACK or resend action\n'
    'Energy Saver OFF | Screen on'),
   ('Return without replay',
    'back\nframe',
    'The queue is empty; viewing a result cannot resend.',
    'meshable. | Energy Saver OFF | MeshCore\n'
    'Battery 50% | MT:0 MC:0 In:0\n'
    'Queued outbox | 0/0 | RAM only\n'
    '\n'
    'No queued messages\n'
    '\n'
    '\n'
    '\n'
    '\n'
    '\n'
    'Back: networks\n'
    'P: hold TX | R: results\n'
    'Last attempt #1: submitted; not delivered\n'
    'Energy Saver OFF | Screen on')),
  'Does adapter acceptance prove the recipient got the message?',
  'No. Delivery remains unknown.',
  'Yes. It is a recipient ACK.'),
 ('draft',
  'Keep an unfinished draft',
  '/docs/messaging#pause-draft',
  (('Create a MeshCore draft',
    'compose mc\nto demo-peer\ntext Keep this draft\nframe',
    'The editor holds the destination and body in RAM.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:0\n'
    'Compose | MeshCore | Wire limit unknown\n'
    '> Destination (9/80 bytes RAM)\n'
    'demo-peer\n'
    '\n'
    'Message (15/160 bytes RAM)\n'
    'Keep this draft\n'
    '\n'
    '\n'
    'Select changes field / reviews\n'
    'Back: pause | Discard: review | Save draft shortcut\n'
    'Messaging + message alerts independent of display\n'
    'Energy Saver OFF | Screen on'),
   ('Pause without sending',
    'back\nframe',
    'Home offers Resume; the draft is not sent or saved.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:0\n'
    '  Networks\n'
    '  Compose Meshtastic (resume draft first)\n'
    '  Compose MeshCore (resume draft first)\n'
    '  Inbox | Unread MT:0 MC:0\n'
    '  Power\n'
    '  Diagnostics\n'
    '  Settings\n'
    '  SD workspace (resume draft first)\n'
    '  Countdown timer\n'
    '  Energy Saver: OFF (select to enable)\n'
    '> Resume MeshCore draft (RAM)\n'
    'Energy Saver OFF | Screen on'),
   ('Resume the original draft',
    'resume\nframe',
    'The original network, destination and body are retained.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:0\n'
    'Compose | MeshCore | Wire limit unknown\n'
    '> Destination (9/80 bytes RAM)\n'
    'demo-peer\n'
    '\n'
    'Message (15/160 bytes RAM)\n'
    'Keep this draft\n'
    '\n'
    '\n'
    'Select changes field / reviews\n'
    'Back: pause | Discard: review | Save draft shortcut\n'
    'Messaging + message alerts independent of display\n'
    'Energy Saver OFF | Screen on'),
   ('Review before queueing',
    'review\nframe',
    'Review displays the destination and text. Stop before confirming.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:0\n'
    'Review before queueing | MeshCore | Wire limit unknown\n'
    'Destination (9/80 bytes RAM)\n'
    'demo-peer\n'
    '\n'
    'Message (15/160 bytes RAM)\n'
    'Keep this draft\n'
    '\n'
    '\n'
    'Confirm queues only; Back edits\n'
    'Discard: review removal | Save draft shortcut\n'
    'Messaging + message alerts independent of display\n'
    'Energy Saver OFF | Screen on')),
  'Does pausing a draft save it across reboot?',
  'No. It remains in volatile RAM.',
  'Yes. It is automatically saved to SD.'),
 ('inbox',
  'Mark an inbox message read',
  '/docs/messaging#inbox',
  (('Open a synthetic inbox',
    'receive mt demo-peer Hello\nreceive mc other Field check\ninbox\nframe',
    'Both networks have one unread message.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Inbox | 1/2 matches | Type to filter\n'
    'All | Find: \n'
    'Meshtastic | Sender unverified\n'
    'demo-peer\n'
    '\n'
    'Hello\n'
    '\n'
    '\n'
    'Confirm: sender view | Select reply | Dismiss: actions\n'
    'Unread | Unread MT:1 MC:1 (RAM)\n'
    'Save draft key: review copy to RAM history\n'
    'Energy Saver OFF | Screen on'),
   ('Open local actions',
    'dismiss\nframe',
    'The review defaults to Keep; it does not immediately remove the message.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Inbox actions | RAM only | Body preview\n'
    'Meshtastic | Sender unverified\n'
    'demo-peer\n'
    '\n'
    'Hello\n'
    '\n'
    'Keep (safe)\n'
    'Mark read (local only)\n'
    'Remove from inbox | Archive copies unaffected\n'
    'Show unread only\n'
    'Add local contact (label only)\n'
    'Energy Saver OFF | Screen on'),
   ('Choose Mark read',
    'next\nframe',
    'Review the exact local action before selecting.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Inbox actions | RAM only | Body preview\n'
    'Meshtastic | Sender unverified\n'
    'demo-peer\n'
    '\n'
    'Hello\n'
    '\n'
    'Keep (safe)\n'
    'Mark read (local only)\n'
    'Remove from inbox | Archive copies unaffected\n'
    'Show unread only\n'
    'Add local contact (label only)\n'
    'Energy Saver OFF | Screen on'),
   ('Apply the local flag',
    'select\nframe',
    'The local unread count changes; no network receipt is sent.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Inbox | 1/2 matches | Type to filter\n'
    'All | Find: \n'
    'Meshtastic | Sender unverified\n'
    'demo-peer\n'
    '\n'
    'Hello\n'
    '\n'
    '\n'
    'Confirm: sender view | Select reply | Dismiss: actions\n'
    'Read | Unread MT:0 MC:1 (RAM)\n'
    'Discard: review cleanup of read matches\n'
    'Energy Saver OFF | Screen on')),
  'Does Mark read send a read receipt?',
  'No. It changes the local RAM inbox only.',
  'Yes. It acknowledges the sender over radio.'),
 ('edit-queued',
  'Correct a queued message',
  '/docs/messaging#edit-queued',
  (('Queue while offline',
    'compose mc\nto demo-peer\ntext Correct this\nreview\nconfirm\noutbox\nframe',
    'The item is still queued; no adapter accepted it.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:1 In:0\n'
    'Queued outbox | 1/1 | RAM only\n'
    '#1 MeshCore | Not submitted\n'
    'demo-peer\n'
    '\n'
    'Correct this\n'
    '\n'
    '\n'
    'Select reviews cancellation; wheel browses\n'
    'Dismiss: review move to draft\n'
    'P: hold TX | R: results\n'
    'Last attempt: none this session\n'
    'Energy Saver OFF | Screen on'),
   ('Review the exact queued ID',
    'dismiss\nframe',
    'Keep queued is selected by default. TX is not frozen by the review.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:1 In:0\n'
    'Return queued message to draft?\n'
    '#1 MeshCore | Not submitted\n'
    'demo-peer\n'
    '\n'
    'Correct this\n'
    '\n'
    '\n'
    'Keep queued (safe)\n'
    'Move to RAM draft\n'
    'TX may proceed until applied; cannot retract\n'
    'Review again before queueing a new ID\n'
    'Energy Saver OFF | Screen on'),
   ('Move into the RAM editor',
    'next\nselect\nframe',
    'The original queue ID is removed; network and body return to the editor.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:0\n'
    'Compose | MeshCore | Wire limit unknown\n'
    'Destination (9/80 bytes RAM)\n'
    'demo-peer\n'
    '\n'
    '> Message (12/160 bytes RAM)\n'
    'Correct this\n'
    '\n'
    '\n'
    'Select changes field / reviews\n'
    'Back: pause | Discard: review | Save draft shortcut\n'
    'Messaging + message alerts independent of display\n'
    'Energy Saver OFF | Screen on'),
   ('Correct and review again',
    'text Corrected message\nreview\nframe',
    'Stop before confirming. A new queue item requires explicit confirmation.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:0\n'
    'Review before queueing | MeshCore | Wire limit unknown\n'
    'Destination (9/80 bytes RAM)\n'
    'demo-peer\n'
    '\n'
    'Message (17/160 bytes RAM)\n'
    'Corrected message\n'
    '\n'
    '\n'
    'Confirm queues only; Back edits\n'
    'Discard: review removal | Save draft shortcut\n'
    'Messaging + message alerts independent of display\n'
    'Energy Saver OFF | Screen on')),
  'Can this retract an already submitted message?',
  'No. Only an exact still-queued ID can move to the RAM editor.',
  'Yes. It recalls messages already accepted by the adapter.'),
 ('cleanup',
  'Free inbox capacity without removing unread messages',
  '/docs/messaging#read-cleanup',
  (('Receive two synthetic messages',
    'receive mc peer old message\nreceive mt other unread arrival\ninbox\nframe',
    'Both arrivals start unread.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Inbox | 1/2 matches | Type to filter\n'
    'All | Find: \n'
    'MeshCore | Sender unverified\n'
    'peer\n'
    '\n'
    'old message\n'
    '\n'
    '\n'
    'Confirm: sender view | Select reply | Dismiss: actions\n'
    'Unread | Unread MT:1 MC:1 (RAM)\n'
    'Save draft key: review copy to RAM history\n'
    'Energy Saver OFF | Screen on'),
   ('Mark just the selected message read',
    'dismiss\nnext\nselect\nframe',
    'Only the selected local flag changes.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Inbox | 1/2 matches | Type to filter\n'
    'All | Find: \n'
    'MeshCore | Sender unverified\n'
    'peer\n'
    '\n'
    'old message\n'
    '\n'
    '\n'
    'Confirm: sender view | Select reply | Dismiss: actions\n'
    'Read | Unread MT:1 MC:0 (RAM)\n'
    'Discard: review cleanup of read matches\n'
    'Energy Saver OFF | Screen on'),
   ('Review cleanup of read matches',
    'discard\nframe',
    'Keep all is selected by default; the count and current scope are shown.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Review cleanup | already-read RAM only\n'
    '1 read matches in current view\n'
    'Unread arrivals remain; no archive changes\n'
    'All | Find: \n'
    'All networks in current query\n'
    '\n'
    '\n'
    'Keep all (safe)\n'
    'Remove reviewed read matches\n'
    'No network receipt or automatic archive erase\n'
    'Back cancels | Select applies reviewed choice\n'
    'Energy Saver OFF | Screen on'),
   ('Remove the reviewed read set',
    'next\nconfirm\nframe',
    'The unread arrival remains. No archive mutation or network receipt occurs.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:1\n'
    'Inbox | 1/1 matches | Type to filter\n'
    'All | Find: \n'
    'Meshtastic | Sender unverified\n'
    'other\n'
    '\n'
    'unread arrival\n'
    '\n'
    '\n'
    'Confirm: sender view | Select reply | Dismiss: actions\n'
    'Unread | Unread MT:1 MC:0 (RAM)\n'
    'Save draft key: review copy to RAM history\n'
    'Energy Saver OFF | Screen on')),
  'Does cleanup erase an unread arrival or saved archive copy?',
  'No. Only reviewed already-read RAM matches are removed.',
  'Yes. Cleanup clears all stored messages.'),
 ('saver',
  'Keep messaging active with screen off',
  '/docs/controls#saver',
  (('Enable Energy Saver',
    'home\nsaver\nframe',
    'Saver is an explicit, reversible mode.',
    'meshable. | ENERGY SAVER ON | Offline\n'
    'Battery 50% | MT:0 MC:0 In:0\n'
    '> Networks\n'
    '  Compose Meshtastic\n'
    '  Compose MeshCore\n'
    '  Inbox | Unread MT:0 MC:0\n'
    '  Power\n'
    '  Diagnostics\n'
    '  Settings\n'
    '  SD workspace\n'
    '  Countdown timer\n'
    '  Energy Saver: ON (select to disable)\n'
    'Messaging + message alerts independent of display\n'
    'ENERGY SAVER ON | Screen on'),
   ('Receive while the screen is off, then wake',
    'screen-off\nreceive mt demo-peer Still here\ntick\nwake\nframe',
    'After wake the unread count shows the synthetic arrival.',
    'meshable. | ENERGY SAVER ON | Offline\n'
    'Battery 50% | MT:0 MC:0 In:1\n'
    '> Networks\n'
    '  Compose Meshtastic\n'
    '  Compose MeshCore\n'
    '  Inbox | Unread MT:1 MC:0\n'
    '  Power\n'
    '  Diagnostics\n'
    '  Settings\n'
    '  SD workspace\n'
    '  Countdown timer\n'
    '  Energy Saver: ON (select to disable)\n'
    'Messaging + message alerts independent of display\n'
    'ENERGY SAVER ON | Screen on'),
   ('Open the inbox',
    'inbox\nframe',
    'The message is available locally in the host simulator.',
    'meshable. | ENERGY SAVER ON | Offline\n'
    'Battery 50% | MT:0 MC:0 In:1\n'
    'Inbox | 1/1 matches | Type to filter\n'
    'All | Find: \n'
    'Meshtastic | Sender unverified\n'
    'demo-peer\n'
    '\n'
    'Still here\n'
    '\n'
    '\n'
    'Confirm: sender view | Select reply | Dismiss: actions\n'
    'Unread | Unread MT:1 MC:0 (RAM)\n'
    'Save draft key: review copy to RAM history\n'
    'ENERGY SAVER ON | Screen on'),
   ('Return home and disable Saver',
    'back\nsaver\nframe',
    'Normal mode returns without requiring a reboot.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:1\n'
    '> Networks\n'
    '  Compose Meshtastic\n'
    '  Compose MeshCore\n'
    '  Inbox | Unread MT:1 MC:0\n'
    '  Power\n'
    '  Diagnostics\n'
    '  Settings\n'
    '  SD workspace\n'
    '  Countdown timer\n'
    '  Energy Saver: OFF (select to enable)\n'
    'Messaging + message alerts independent of display\n'
    'Energy Saver OFF | Screen on')),
  'Does this prove physical battery savings or RF reception?',
  'No. This is a synthetic host workflow.',
  'Yes. It verifies the physical Pager.'),
 ('contact',
  'Save and find a local contact',
  '/docs/storage#sender-label',
  (('Receive on two networks',
    'receive mc same Trail message\nreceive mt same Other network\ninbox\nframe',
    'The same raw address on two networks is not the same local contact.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Inbox | 1/2 matches | Type to filter\n'
    'All | Find: \n'
    'MeshCore | Sender unverified\n'
    'same\n'
    '\n'
    'Trail message\n'
    '\n'
    '\n'
    'Confirm: sender view | Select reply | Dismiss: actions\n'
    'Unread | Unread MT:1 MC:1 (RAM)\n'
    'Save draft key: review copy to RAM history\n'
    'Energy Saver OFF | Screen on'),
   ('Open the label-only editor',
    'dismiss\nprevious\nselect\nframe',
    'Capture the exact selected network/address; only the label can be edited.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Add sender label | identity unverified\n'
    'MeshCore\n'
    'Address\n'
    'same\n'
    '\n'
    'Label\n'
    '\n'
    '\n'
    'Confirm applies RAM | Back cancels\n'
    'Saver shortcut: toggle | Screen off: shortcut\n'
    'Messaging + message alerts independent of display\n'
    'Energy Saver OFF | Screen on'),
   ('Confirm the local label',
    'type R\ntype o\ntype v\ntype e\ntype r\nconfirm\nframe',
    'The label is in RAM; no verified identity or network action.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Inbox 1/2 | Local: Rover\n'
    'All | Find: \n'
    'MeshCore | Sender unverified\n'
    'same\n'
    '\n'
    'Trail message\n'
    '\n'
    '\n'
    'Confirm: sender view | Select reply | Dismiss: actions\n'
    'Unread | Unread MT:1 MC:1 (RAM)\n'
    'Save draft key: review copy to RAM history\n'
    'Energy Saver OFF | Screen on'),
   ('Find by label',
    'type R\ntype o\nframe',
    'Only the MeshCore entry matches; the original address is still visible.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Inbox 1/1 | Local: Rover\n'
    'All | Find: Ro\n'
    'MeshCore | Sender unverified\n'
    'same\n'
    '\n'
    'Trail message\n'
    '\n'
    '\n'
    'Confirm: sender view | Select reply | Dismiss: actions\n'
    'Unread | Unread MT:1 MC:1 (RAM)\n'
    'Save draft key: review copy to RAM history\n'
    'Energy Saver OFF | Screen on')),
  'Does a local label authenticate a sender?',
  'No. It is unverified metadata for the exact network/address.',
  'Yes. The label proves the sender’s identity.'),
 ('conversation',
  'Find a contact and open retained conversation',
  '/docs/messaging#contact-conversation',
  (('Filter local contacts',
    'archive-on\n'
    'receive mc same Trail message\n'
    'receive mt same Other network\n'
    'contact mc same Trail\n'
    'contact mt same Other\n'
    'contacts-view\n'
    'type T\n'
    'type r\n'
    'frame',
    'Filter by local label, address or network. Identical addresses on different networks stay '
    'separate.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Contacts | network-qualified\n'
    '1/1 | MeshCore\n'
    'Trail\n'
    '\n'
    '\n'
    'same\n'
    '\n'
    'RAM changes; explicit SD save required\n'
    'Select compose | Confirm actions | Dismiss remove\n'
    'All | Find: Tr\n'
    'Messaging + message alerts independent of display\n'
    'Energy Saver OFF | Screen on'),
   ('Review the exact contact',
    'confirm\nframe',
    'Cancel is selected first. The raw network and address remain visible.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Contact actions | local, unverified\n'
    'MeshCore\n'
    'Trail\n'
    '\n'
    'same\n'
    '\n'
    '\n'
    'Cancel (safe)\n'
    'Open retained conversation\n'
    'Rename local label\n'
    'No network action or disk write\n'
    'Energy Saver OFF | Screen on'),
   ('Open retained conversation',
    'next\nselect\nframe',
    'Only the selected network and address appear. Queued history is not delivery evidence.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Contact history | retained, not delivery proof\n'
    'MeshCore | Find: \n'
    '1/1 | MeshCore | RX\n'
    'same\n'
    '\n'
    'Trail message\n'
    '\n'
    '\n'
    'Confirm: new draft | Back: contacts\n'
    'Discard: one | Select: reply | No clear-all\n'
    'Local label (unverified): Trail\n'
    'Energy Saver OFF | Screen on'),
   ('Start an empty draft',
    'confirm\nframe',
    'The editor opens to the exact contact. Nothing is replayed, queued or saved.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Compose | MeshCore | Wire limit unknown\n'
    'Locked recipient (4/80 bytes RAM)\n'
    'same\n'
    '\n'
    '> Message (0/160 bytes RAM)\n'
    '\n'
    '\n'
    '\n'
    'Select reviews | Recipient fixed\n'
    'Back: pause | Discard: review | Save draft shortcut\n'
    'Queue/discard returns to source view\n'
    'Energy Saver OFF | Screen on')),
  'Does a conversation draft resend retained messages?',
  'No. It starts with an empty body.',
  'Yes. It resends the last queued message.'),
 ('selective-history',
  'Retain a message without recording everything',
  '/docs/messaging#selective-history',
  (('Review the selected inbox entry',
    'receive mc same Keep this\nreceive mt same Other message\ninbox\ndraft-save-key\nframe',
    'Keep inbox only is selected first; continuous recording remains off.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Copy selected inbox message to RAM history?\n'
    'MeshCore | Sender unverified\n'
    'same\n'
    '\n'
    'Keep this\n'
    '\n'
    '\n'
    'Keep inbox only (safe)\n'
    'Copy to RAM history (may duplicate)\n'
    'Explicit SD save needed; unread unchanged\n'
    '\n'
    'Energy Saver OFF | Screen on'),
   ('Copy to RAM history',
    'next\nselect\nhistory-view\nframe',
    'The selected entry is copied with network and provenance; no SD save.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'History | archived, not live inbox/outbox\n'
    'All | Find: \n'
    '1/1 | MeshCore | RX\n'
    'same\n'
    '\n'
    'Keep this\n'
    '\n'
    '\n'
    'Wheel / Type filter | Confirm scope | Losses: 0\n'
    'Discard: one | Dismiss: all | Select: reply\n'
    'Messaging + message alerts independent of display\n'
    'Energy Saver OFF | Screen on'),
   ('Review one history entry',
    'discard\nframe',
    'Cancel is selected first. Discard here means a single reviewed row.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Remove ONE reviewed history entry | RAM only\n'
    'MeshCore | Sender unverified\n'
    'same\n'
    '\n'
    'Keep this\n'
    '\n'
    '\n'
    'Cancel (safe)\n'
    'Remove one from RAM\n'
    'Saver shortcut: toggle | Screen off: shortcut\n'
    'Other copies unaffected; not secure erase\n'
    'Energy Saver OFF | Screen on'),
   ('Remove only the reviewed row',
    'next\nconfirm\nframe',
    'The loaded history is empty, while the inbox remains intact. Explicit save is separate.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'History | archived, not live inbox/outbox\n'
    'All | Find: \n'
    'No selected match; type or turn wheel\n'
    '\n'
    '\n'
    '\n'
    '\n'
    '\n'
    '\n'
    'Back: exit scope/view | Dismiss: review clear all\n'
    'Messaging + message alerts independent of display\n'
    'Energy Saver OFF | Screen on')),
  'Does removing a RAM history row erase old journal slots?',
  'No. Old slots and other copies are unaffected.',
  'Yes. It securely erases every copy.'),
 ('adapter-reports',
  'Inspect adapter reports without assuming delivery',
  '/docs/messaging#adapter-reports',
  (('Track a synthetic submission',
    'networks\n'
    'mc\n'
    'tx-track mc\n'
    'compose mc\n'
    'to peer\n'
    'text Example\n'
    'review\n'
    'confirm\n'
    'pump\n'
    'outbox\n'
    'type r\n'
    'frame',
    'The adapter accepted the item; an independently correlated report is pending.',
    'meshable. | Energy Saver OFF | MeshCore\n'
    'Battery 50% | MT:0 MC:0 In:0\n'
    'TX results | 1/1 | RAM only\n'
    '#1 MeshCore\n'
    'Adapter accepted; delivery unknown\n'
    'Awaiting adapter report\n'
    'Busy deferrals: 0\n'
    '\n'
    'Older results omitted: 0\n'
    'No destination or body retained here\n'
    'Wheel: browse | Back: queued outbox\n'
    'Control Center: view network filter\n'
    'Read only; no ACK or resend action\n'
    'Energy Saver OFF | Screen on'),
   ('Service a report while the screen is off',
    'screen-off\ntx-report mc response\ntick\nwake\nframe',
    'The report is retained after wake, but does not prove delivery.',
    'meshable. | Energy Saver OFF | MeshCore\n'
    'Battery 50% | MT:0 MC:0 In:0\n'
    'TX results | 1/1 | RAM only\n'
    '#1 MeshCore\n'
    'Adapter accepted; delivery unknown\n'
    'Adapter response; not delivery proof\n'
    'Busy deferrals: 0\n'
    '\n'
    'Older results omitted: 0\n'
    'No destination or body retained here\n'
    'Wheel: browse | Back: queued outbox\n'
    'Control Center: view network filter\n'
    'Read only; no ACK or resend action\n'
    'Energy Saver OFF | Screen on'),
   ('Reject a conflicting duplicate',
    'tx-report mc timeout\ntick\nframe',
    'The first matched observation remains unchanged; no new queue item is created.',
    'meshable. | Energy Saver OFF | MeshCore\n'
    'Battery 50% | MT:0 MC:0 In:0\n'
    'TX results | 1/1 | RAM only\n'
    '#1 MeshCore\n'
    'Adapter accepted; delivery unknown\n'
    'Adapter response; not delivery proof\n'
    'Busy deferrals: 0\n'
    '\n'
    'Older results omitted: 0\n'
    'No destination or body retained here\n'
    'Wheel: browse | Back: queued outbox\n'
    'Control Center: view network filter\n'
    'Read only; no ACK or resend action\n'
    'Energy Saver OFF | Screen on'),
   ('Return to the empty queue',
    'back\nframe',
    'Read-only observation never sends or replays a message.',
    'meshable. | Energy Saver OFF | MeshCore\n'
    'Battery 50% | MT:0 MC:0 In:0\n'
    'Queued outbox | 0/0 | RAM only\n'
    '\n'
    'No queued messages\n'
    '\n'
    '\n'
    '\n'
    '\n'
    '\n'
    'Back: networks\n'
    'P: hold TX | R: results\n'
    'Last attempt #1: submitted; not delivered\n'
    'Energy Saver OFF | Screen on')),
  'Does a synthetic adapter report establish radio delivery?',
  'No. It is a local test observation only.',
  'Yes. It proves recipient delivery.'),
 ('network-triage',
  'Triage mixed-network messages without switching radio',
  '/docs/messaging#network-triage',
  (('Start with both networks',
    'archive-on\nreceive mt same MT message\nreceive mc same MC message\ninbox\nframe',
    'Two messages remain in RAM, one on each network.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Inbox | 1/2 matches | Type to filter\n'
    'All | Find: \n'
    'Meshtastic | Sender unverified\n'
    'same\n'
    '\n'
    'MT message\n'
    '\n'
    '\n'
    'Confirm: sender view | Select reply | Dismiss: actions\n'
    'Unread | Unread MT:1 MC:1 (RAM)\n'
    'Save draft key: review copy to RAM history\n'
    'Energy Saver OFF | Screen on'),
   ('Choose Meshtastic in Control Center',
    'control-center\nprevious\nselect\nframe',
    'The viewing filter changes without activating a radio.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Inbox | 1/1 matches | Type to filter\n'
    'Meshtastic | Find: \n'
    'Meshtastic | Sender unverified\n'
    'same\n'
    '\n'
    'MT message\n'
    '\n'
    '\n'
    'Confirm: sender view | Select reply | Dismiss: actions\n'
    'Unread | Unread MT:1 MC:1 (RAM)\n'
    'Save draft key: review copy to RAM history\n'
    'Energy Saver OFF | Screen on'),
   ('Browse MeshCore only',
    'view-network\nframe',
    'Only the MeshCore row is visible; both messages are retained.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Inbox | 1/1 matches | Type to filter\n'
    'MeshCore | Find: \n'
    'MeshCore | Sender unverified\n'
    'same\n'
    '\n'
    'MC message\n'
    '\n'
    '\n'
    'Confirm: sender view | Select reply | Dismiss: actions\n'
    'Unread | Unread MT:1 MC:1 (RAM)\n'
    'Save draft key: review copy to RAM history\n'
    'Energy Saver OFF | Screen on'),
   ('Open independently filtered history',
    'history-view\nview-network\nframe',
    'The history filter is independent; retained records are not delivery evidence.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'History | archived, not live inbox/outbox\n'
    'Meshtastic | Find: \n'
    '1/1 | Meshtastic | RX\n'
    'same\n'
    '\n'
    'MT message\n'
    '\n'
    '\n'
    'Wheel / Type filter | Confirm scope | Losses: 0\n'
    'Discard: one | Select: reply | No clear-all\n'
    'Messaging + message alerts independent of display\n'
    'Energy Saver OFF | Screen on')),
  'Does the viewing filter switch the active radio?',
  'No. It changes only which local rows are visible.',
  'Yes. It activates the selected network.'),
 ('contextual-reply',
  'Keep replies bound to the conversation',
  '/docs/messaging#contextual-reply',
  (('Choose a MeshCore sender',
    'archive-on\n'
    'receive mt same Other network\n'
    'receive mc same Field check\n'
    'inbox\n'
    'view-network\n'
    'view-network\n'
    'frame',
    'Same raw address, different network. Only MeshCore is visible.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Inbox | 1/1 matches | Type to filter\n'
    'MeshCore | Find: \n'
    'MeshCore | Sender unverified\n'
    'same\n'
    '\n'
    'Field check\n'
    '\n'
    '\n'
    'Confirm: sender view | Select reply | Dismiss: actions\n'
    'Unread | Unread MT:1 MC:1 (RAM)\n'
    'Save draft key: review copy to RAM history\n'
    'Energy Saver OFF | Screen on'),
   ('Compose with a fixed recipient',
    'select\ntext On my way\nframe',
    'The original network and address are fixed; only the body is editable.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:0 In:2\n'
    'Compose | MeshCore | Wire limit unknown\n'
    'Locked recipient (4/80 bytes RAM)\n'
    'same\n'
    '\n'
    '> Message (9/160 bytes RAM)\n'
    'On my way\n'
    '\n'
    '\n'
    'Select reviews | Recipient fixed\n'
    'Back: pause | Discard: review | Save draft shortcut\n'
    'Queue/discard returns to source view\n'
    'Energy Saver OFF | Screen on'),
   ('Review and queue locally',
    'review\nconfirm\nframe',
    'The exact inbox view returns. A queue item is not delivery.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:1 In:2\n'
    'Inbox | 1/1 matches | Type to filter\n'
    'MeshCore | Find: \n'
    'MeshCore | Sender unverified\n'
    'same\n'
    '\n'
    'Field check\n'
    '\n'
    '\n'
    'Confirm: sender view | Select reply | Dismiss: actions\n'
    'Unread | Unread MT:1 MC:1 (RAM)\n'
    'Save draft key: review copy to RAM history\n'
    'Energy Saver OFF | Screen on'),
   ('Visit conversation and start another draft',
    'confirm\nconfirm\nconfirm\nframe',
    'The retained conversation opens a blank locked draft, without replay.',
    'meshable. | Energy Saver OFF | Offline\n'
    'Battery 50% | MT:0 MC:1 In:2\n'
    'Compose | MeshCore | Wire limit unknown\n'
    'Locked recipient (4/80 bytes RAM)\n'
    'same\n'
    '\n'
    '> Message (0/160 bytes RAM)\n'
    '\n'
    '\n'
    '\n'
    'Select reviews | Recipient fixed\n'
    'Back: pause | Discard: review | Save draft shortcut\n'
    'Queue/discard returns to source view\n'
    'Energy Saver OFF | Screen on')),
  'Does contextual reply change the active radio?',
  'No. It captures the exact local recipient and queues only on explicit confirmation.',
  'Yes. It activates the recipient network.'))

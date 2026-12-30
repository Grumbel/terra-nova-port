# Keys of the game

From the code of version 1.09, compared with the reference card. Keys with a
star are not on the card. Letters work with and without Shift, unless noted.

## Movement

These are read while held, by their place on a US keyboard.

| Key | Function |
| --- | --- |
| W, Up | Walk forward at full speed |
| S | Walk forward slowly |
| X, Down | Walk back |
| A, D, Left, Right | Turn |
| Z, C, Alt+Left *, Alt+Right * | Sidestep |
| Shift + movement | Bound, which is faster |
| Space | Jump jets |
| ` | Crouch, and stand up again |

## View and aim

| Key | Function |
| --- | --- |
| R, V, keypad 8 *, keypad 2 * | Look up, down |
| Q, E, keypad 4 *, keypad 6 * | Look left, right |
| F, keypad 5 * | Center the view |
| Left button | Fire at the cursor |
| Right button | Lock on to the target |
| T, [ * | Previous target |
| Y | Next target |
| 1 to 4 | Select a weapon. The key of the current one selects the other of the pair 1 and 2, or 3 and 4 |
| 5 | Use the A.S.F., the special equipment |

## Displays

| Key | Function |
| --- | --- |
| G | Full screen |
| Tab | Panels in full screen |
| I | Infrared |
| + or =, - | Zoom the view |
| B | Views to the left, rear and right in the panels |
| 9 * | Next page of the left panel, if it has several |
| 0 * | Next page of the right panel |
| F8 | Objectives |
| O | Options, and back |
| ?, H * | Help |

## Map

| Key | Function |
| --- | --- |
| M | Large map |
| N | Center on the player |
| < or comma, > or period | Zoom |
| F9, F10, F11, F6 | Squad, sensor ranges, weapon ranges, mission |
| Left button, right button held | Place a marker, move the map |

## Squad

| Key | Function |
| --- | --- |
| F1, F2, F3 | Talk to a member |
| F4 | Talk to all |
| Enter | Call the dropship |
| Ctrl+left button | Orders at the cursor |
| Ctrl+right button | Attack this |
| Alt+A | Aggressive attack |
| Alt+C | Take cover |
| Alt+D | Cautious advance |
| Alt+F | Assume formation |
| Alt+H | Hold fire |
| Alt+M | Follow me |
| Alt+N | Go to the marker |
| Alt+P | Go to the pickup point |
| Alt+R | Retreat |
| Alt+S | Report status |
| Alt+T | Attack my target |

## Drone

| Key | Function |
| --- | --- |
| Ctrl + movement or view | Control the drone |
| Ctrl+Page Up, Ctrl+Page Down | Higher, lower |
| Ctrl+Home | Call it back |

## Game

| Key | Function |
| --- | --- |
| P, Pause | Pause |
| Print Screen | Save the picture as a PCX file |
| Ctrl+Escape | Abort the mission |
| Alt+X | Leave the game |
| Alt+J * | Take the present position of the joystick for its middle |
| Escape | Skip a video |

L * and Backspace * have code too, but changed nothing on the screen in a
random mission.

Do not press Ctrl+Alt+5, 6 or 7 *. They stop for a debugger of the developers,
which ends the game.

The port adds Alt+Enter for full screen, Alt+G for the 3D view as the game
draws it, Ctrl+F10 to release the mouse and F12 or F7 for the port menu.
F6 sends the game's original F12 for the mission layer on the map.

## In the code

A key is its ASCII code plus 200h for Ctrl, 400h for Alt, 1000h or 2000h for
Shift and the like, or 800h plus the scan code for keys without a character.

| Address | Content |
| --- | --- |
| `10a30` | Keys that work everywhere |
| `41c60` | Keys in a mission |
| `145454` | Orders with Alt, 22 bytes each |
| `146338` | Scan codes for movement |
| `146344` | The stick position for each of them |
| `a3f2f` | Keys for the view and the drone |

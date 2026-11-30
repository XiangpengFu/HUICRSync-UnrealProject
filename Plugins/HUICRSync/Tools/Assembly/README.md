# HUICRSync showcase and assembly puzzles

Start in the three-asset showcase. Both PC maps use the same single-screen nDisplay setup, with one 2560 × 1440 viewport on screen 0. After calibration, the Host can select **Open puzzles** above the main screen to take the PC and every connected headset into the puzzle room. The Host can select **Back to showcase** next to the puzzle button to bring everyone back. Guests can assemble, score and replay puzzles. The first puzzle each time the group enters is an arch bridge. **Play again** cycles through the bridge, house and castle.

| Plugin folder | Contents |
| --- | --- |
| `Content/Maps/PC` | `Main_PC` (three-asset showcase) and `Assembly_PC` (puzzles). |
| `Content/Maps/HMD` | `Main_HMD` (three-asset showcase) and `Assembly_HMD` (puzzles). The supplied example project includes the Epic mannequin assets used by the skeleton example. |
| `Content/Demos/Assembly` | Puzzle definitions, meshes, materials and the spawn box Blueprint. |
| `Source/HUICRSyncDemos` | Puzzle interaction, scoring, rounds and headset buttons. |
| `SourceArt` | Editable source models. |
| `Tools/Assembly` | Build, launch and install scripts for the supplied example project. |

## Build and launch

Run from the project root on Windows with the project's Meta Unreal Engine, Android SDK and Git LFS assets installed. Substitute the path to your engine.

```powershell
.\Plugins\HUICRSync\Tools\Assembly\Package-Assembly.ps1 -Platform PC -EngineRoot D:\UE\UE\UnrealEngine-5.6
.\Plugins\HUICRSync\Tools\Assembly\Package-Assembly.ps1 -Platform Quest -EngineRoot D:\UE\UE\UnrealEngine-5.6
```

1. Open `Build/Mybuild/Assembly/PC/Windows/Start-Assembly.cmd` on the PC that drives your screen. The supplied nDisplay configuration has one 2560 × 1440 viewport. The launcher keeps this computer's calibration in `%LOCALAPPDATA%\HUICRAssembly\Saved\SaveGames` across package updates.
2. From `Build/Mybuild/Assembly/Quest/Android_ASTC`, run `.\Install-Assembly.ps1` with one USB-authorized Quest attached. With two attached, run `.\Install-Assembly.ps1 -Serial 'serial-A','serial-B'` using the device IDs from `adb devices`. The installer updates the APK and copies the OBB containing the maps and meshes.
3. Connect the PC and headsets to the same local network. Open **HUICR Assembly** on both headsets. Enter the PC address in the connection menu. Use **Space Setup** if needed to outline the physical screen and give it Meta’s **Screen** tag. Allow scene access and calibrate each headset. Each headset stores its own Assembly calibration.
4. Once the Host selects **Open puzzles**, pick up a piece on your side of the screen, turn it and reach through the display to place it in the highlighted outline. With two headsets, each player can move a different piece. Select **Confirm puzzle** above the main screen and release any held pieces to see the score. Either player can select **Play again**. Only the Host sees **Back to showcase**.

## Headset grab settings

Open `Assembly_HMD` and follow **World Settings → GameMode Override → Default Pawn Class** to `BP_HUICRPawn_HMD`. You can also enable **Show Plugin Content** and browse to `/HUICRSync/Blueprints/HUICRSyncActor/Pawn`. Select `IsdkHandRigComponentLeft` or `IsdkHandRigComponentRight`, then open **Interaction SDK → Grab Interaction → Grabber** in Details. **Allowed Grab Detectors** selects Hand Grab, Distance Grab and Ray Grab. **Allowed Input Methods** selects Pinch and Palm. The demo and the original example share this Pawn.

Bridge pieces use the ISDK **Manipulate In Place** motion for distance and ray grabs. Aim at a piece and hold the trigger. The piece starts where you selected it. Moving the controller 10 cm moves the piece 10 cm, and turning your wrist rotates the piece in place. Release the trigger to leave it floating. Direct grabs use the same ISDK grab transformer at the point where you take hold. These object settings live in `AAssemblyPiece::InstallHandInteraction`.

## Author another puzzle

Duplicate `/HUICRSync/Demos/Assembly/Puzzles/DA_ArchBridge`. Give each piece a unique key, a mesh with simple collision and a target pose relative to the round manager. Configure position and angle tolerances and any equivalent orientations. For an optional join marker, select two piece keys and a mesh-local contact point on each.

In `Assembly_PC`, select **Bridge Assembly → Puzzle → Piece Spawn Area** to choose the placed `BP_PuzzlesSpawn`. Move or resize its Box to arrange the starting pieces. Point its local +X toward the screen. Every round lays out the pieces across its Y/Z plane, keeping their authored starting rotations relative to the box and their original sizes. Leave the field empty to use each definition’s full board-relative Start Pose instead.

In `Assembly_PC`, select the round manager. **Puzzle Definition** sets the opening puzzle. **Additional Puzzles** lists the next puzzles in play order. After the last entry the manager returns to the opening puzzle. An empty list repeats the current puzzle. To override the next round from a Blueprint, call `Set Next Puzzle` on the PC before replay. Selecting a listed puzzle continues the sequence from that entry. Selecting an unlisted puzzle inserts it for one round and then resumes the sequence. For a packaged demo, put meshes in `/HUICRSync/Demos/Assembly/Meshes` and reference the definition from the PC level. The Quest resolves the mesh named by the PC and converts the authoritative pose into its own calibrated space.

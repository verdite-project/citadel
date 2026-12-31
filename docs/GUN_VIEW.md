# Modern Gun View

Gameplay > Modern Gun View in the player menu (F1), settings.json's `"modern_gun_view"`. Off, the PS2's way, is the default.

The game holds a raised gun in the middle of the picture. On, it is at the right, as in modern first person games; one
held in the left hand is at the left, as the game mirrors the arms for it. Shots leave the eye along the aim either way,
and the crosshair, the laser and the muzzle flash need nothing: the last two take their place from the gun.

`Player_HoldGunAside` (`work/src/game/player/player.c`) moves the arms' root bone, which the gun hangs from, before the
pitch and the bob. How far is a small table by weapon type: a new balance is a new number there. The gun is not turned,
since a barrel along the aim is drawn toward the middle anyway. Two-handed guns are not raised, as that shows where the
arms' model ends. The rifles and the machine gun swing out to the right as they are reloaded, so they
ease back toward the middle for it. Bows, crossbows and melee weapons are left as they are.

QR LOGIN v2 - QR code sign-in on the real Windows 10/11 login screen
====================================================================

Adds a "QR Login" tile to the Windows login screen (and the Win+L lock
screen). Open the QR Login app on your phone (same Wi-Fi), scan the QR
code, touch the fingerprint sensor - the PC signs in.
Only phones added with the QR Login app can sign in. Your normal Windows
password tile ALWAYS stays as a backup.


!!! WARNING / DISCLAIMER - READ FIRST !!!
-----------------------------------------
USE AT YOUR OWN RISK.

This project changes how Windows signs you in:
- It installs a Credential Provider (the login tile).
- It stores your Windows password in a protected LSA secret.
- It edits the registry, firewall rules and scheduled tasks.
- It turns off Windows auto-login.

A mistake, a Windows update or a conflict with other software could
lock you out of your PC or change how your system works.

- This software is provided "AS IS", without any warranty.
- The author is NOT responsible for any damage, data loss, lockout,
  security problem or any change to your operating system or computer
  caused by using, installing or uninstalling this software.
- Back up your important files before installing.
- Do not install it on computers you do not own or manage.

By using this software you accept these terms.


REQUIREMENTS
------------
PC:    Windows 10/11, signing in with a password.
PHONE: Android 6 or newer, a fingerprint sensor, a screen lock
       (PIN/pattern) and at least one fingerprint saved in Settings.
       The phone must be on the SAME Wi-Fi as the PC.


BEFORE YOU START
----------------
1. Take a photo of RESTORE-GUIDE.txt with your phone.
2. Know your Windows password (you need it for setup, and as a backup).


INSTALL
-------
1. Put ALL these files in the same folder
   (for example C:\QRLogin, together with your startup.wav and
   shutdown.wav if you want sounds).
2. Run QRLoginSetup.exe (it asks for admin permission).
   If Windows says "Windows protected your PC": More info -> Run anyway.
3. Check your Windows account and type your Windows password.
4. Click "Install / Update".
5. Click "Add phone...", connect the phone to the same Wi-Fi and scan
   the QR code in that window. On the phone:
   a. Tap "Download QR Login app", open the file, tap Install
      (allow "install unknown apps" for the browser if asked).
      If Play Protect warns: "More details" -> "Install anyway".
   b. Go back to the page and tap "Add with fingerprint app"
      (or open the QR Login app and scan the "Add phone" QR code).
   c. The app says "Phone added!". Done.
   NOTE: phones from the old QR Lock (account.json) no longer work -
   add them again with the app.
6. Press Win+L to see it. Restart to see it at startup.


SIGNING IN
----------
1. Open the QR Login app on the phone - the camera is ready.
   (First time: tap "Allow" for the camera.)
2. Point it at the QR code on the login screen.
3. The PC shows a number (for example "Number 47"). Tap the SAME
   number on your phone.
4. Touch the fingerprint sensor. Done!

Wrong number? That QR code stops working and a new one appears.
5 wrong tries in a row = phone sign-in pauses for 60 seconds.

You can also scan with the normal camera app and tap "Sign in with
fingerprint" on the page that opens - it opens the same app.

Changed or added a fingerprint on the phone? For safety the app resets
itself: add the phone again with "Add phone...".

Lost your phone? Sign in with your password, open QRLoginSetup.exe,
click "Phones & history", choose the phone and click "Remove this phone".


WHAT SETUP CHANGES
------------------
- Copies QRLockCP.dll to C:\Program Files\QRLock and adds the tile
- Saves your Windows password in a protected Windows secret (LSA).
  v2: if the PC has a TPM chip, the password is first encrypted with a
  key that lives INSIDE the TPM, so only this PC can unlock it.
- Opens TCP port 8765 in Windows Firewall, for your home network only
- Writes a login history to C:\ProgramData\QRLogin\history.log
- Turns OFF Windows auto-login, so the login screen shows
- Removes the old "PC Lock" startup task (optional checkbox)
- Writes C:\QRLogin-RESTORE.cmd (emergency switch-off)
- (optional) Plays your startup.wav when you sign in or unlock, and
  your shutdown.wav when you shut down, restart or sign out
  (QRLoginSound.exe runs quietly in the background + a "QR Login Sound" task)
- (optional) XP-style sign-in background: copies the picture and turns
  off the blur. Windows only lets YOU choose the lock screen picture,
  so setup opens Settings and tells you the 3 clicks.

Uninstall in QRLoginSetup.exe undoes all of this (auto-login stays off).


WHAT'S NEW IN v2
----------------
- Number matching: pick the number shown on the PC before the
  fingerprint (stops tricks where someone shows you your PC's QR code)
- TPM protection for the saved Windows password
- Lockout after 5 wrong tries, firewall limited to your home network
- "Phones & history": see each phone by name, remove one phone,
  and see every QR login (OK / FAILED / LOCKED)
- Phones with a separate security chip (StrongBox) keep the key there

UPDATING FROM v1: run the new QRLoginSetup.exe -> "Install / Update"
(type your password again), and install the new QRLogin.apk on your
phone (it updates the app; no need to add the phone again).
The old v1 app cannot sign in to a v2 PC - it will ask you to update.

ALREADY INSTALLED?
------------------
Run the new QRLoginSetup.exe again and click "Install / Update"
(type your Windows password again). It replaces the old files.


IF SOMETHING GOES WRONG
-----------------------
Read RESTORE-GUIDE.txt.


FILES
-----
QRLoginSetup.exe   installs / updates / uninstalls QR Login
QRLockCP.dll       the login tile
QRLoginSound.exe   plays the startup / shutdown sounds
QRLogin.apk        the phone app (setup sends it to your phone; keep it here)
XP-login-background-*.png   XP-style sign-in pictures
RESTORE-GUIDE.txt  what to do if you cannot sign in
source\            the C++ (login tile), VB.NET (setup) and Android app
                   source code


CREDITS
-------
Made by Clint, with help from Claude (Anthropic).
QR scanning in the Android app uses ZXing (Apache License 2.0).

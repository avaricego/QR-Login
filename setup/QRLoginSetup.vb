' ============================================================================
'  QRLoginSetup.vb - installs / removes "QR Login" on the real Windows login screen
'
'  What Install does:
'   1. checks your Windows password (so the QR tile can sign you in)
'   2. saves it in a protected Windows secret (LSA) that only the system can read
'      v2: encrypted first with a key inside this PC's TPM (see Tpm.vb), when the PC has a TPM
'   3. saves your name, PIN and remembered phones (from QR Lock's account.json if found)
'   4. copies QRLockCP.dll to C:\Program Files\QRLock and registers it
'   5. opens port 8765 in the firewall, turns off Windows auto-login,
'      removes the old "PC Lock" startup task, writes C:\QRLogin-RESTORE.cmd
'  The normal password tile always stays as a backup.
' ============================================================================
Imports System.Drawing
Imports System.Runtime.InteropServices
Imports System.Security.Cryptography
Imports System.Web.Script.Serialization
Imports System.Windows.Forms
Imports Microsoft.Win32

Public Module SetupProgram
    Friend Const Clsid As String = "{96A3F8AB-32AD-46A0-9256-D9D73136A753}"
    Friend Const SecretName As String = "L$QRLockLogonPassword"
    Friend Const SettingsKey As String = "SOFTWARE\QRLock"
    Friend ReadOnly InstallDir As String = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "QRLock")
    Friend ReadOnly DllTarget As String = Path.Combine(InstallDir, "QRLockCP.dll")
    Friend ReadOnly SetupDir As String = AppDomain.CurrentDomain.BaseDirectory

    <STAThread>
    Public Sub Main()
        Application.EnableVisualStyles()
        Application.SetCompatibleTextRenderingDefault(False)
        Application.Run(New SetupForm())
    End Sub

    ' ---------------------------------------------------------------- Windows API
    <DllImport("advapi32.dll", SetLastError:=True, CharSet:=CharSet.Unicode)>
    Private Function LogonUser(user As String, domain As String, password As String, logonType As Integer, provider As Integer, ByRef token As IntPtr) As Boolean
    End Function
    <DllImport("kernel32.dll")> Private Function CloseHandle(h As IntPtr) As Boolean
    End Function

    <StructLayout(LayoutKind.Sequential)>
    Private Structure LSA_UNICODE_STRING
        Public Length As UShort
        Public MaximumLength As UShort
        Public Buffer As IntPtr
    End Structure
    <StructLayout(LayoutKind.Sequential)>
    Private Structure LSA_OBJECT_ATTRIBUTES
        Public Length As Integer
        Public RootDirectory As IntPtr
        Public ObjectName As IntPtr
        Public Attributes As Integer
        Public SecurityDescriptor As IntPtr
        Public SecurityQualityOfService As IntPtr
    End Structure
    <DllImport("advapi32.dll")> Private Function LsaOpenPolicy(systemName As IntPtr, ByRef attributes As LSA_OBJECT_ATTRIBUTES, access As Integer, ByRef policy As IntPtr) As UInteger
    End Function
    <DllImport("advapi32.dll")> Private Function LsaStorePrivateData(policy As IntPtr, ByRef key As LSA_UNICODE_STRING, ByRef data As LSA_UNICODE_STRING) As UInteger
    End Function
    <DllImport("advapi32.dll", EntryPoint:="LsaStorePrivateData")> Private Function LsaDeletePrivateData(policy As IntPtr, ByRef key As LSA_UNICODE_STRING, data As IntPtr) As UInteger
    End Function
    <DllImport("advapi32.dll")> Private Function LsaClose(policy As IntPtr) As UInteger
    End Function
    <DllImport("advapi32.dll")> Private Function LsaNtStatusToWinError(status As UInteger) As Integer
    End Function
    <DllImport("kernel32.dll", SetLastError:=True, CharSet:=CharSet.Unicode)> Private Function MoveFileEx(src As String, dst As String, flags As Integer) As Boolean
    End Function

    ''' <summary>Returns "" if Windows accepts the password, otherwise an error message.</summary>
    Friend Function CheckWindowsPassword(domain As String, user As String, password As String) As String
        Dim token As IntPtr
        If LogonUser(user, domain, password, 2, 0, token) Then       ' 2 = interactive logon
            CloseHandle(token)
            Return ""
        End If
        Return New System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error()).Message
    End Function

    Private Function MakeLsaString(s As String) As LSA_UNICODE_STRING
        Return New LSA_UNICODE_STRING With {
            .Buffer = Marshal.StringToHGlobalUni(s),
            .Length = CUShort(s.Length * 2), .MaximumLength = CUShort(s.Length * 2 + 2)}
    End Function

    ''' <summary>Saves (or with Nothing, deletes) the Windows password in the LSA secret.</summary>
    Friend Sub SetSecret(password As String)
        Dim attrs As New LSA_OBJECT_ATTRIBUTES With {.Length = Marshal.SizeOf(GetType(LSA_OBJECT_ATTRIBUTES))}
        Dim policy As IntPtr
        Dim st = LsaOpenPolicy(IntPtr.Zero, attrs, &H20, policy)            ' POLICY_CREATE_SECRET
        If st <> 0 Then Throw New System.ComponentModel.Win32Exception(LsaNtStatusToWinError(st))
        Dim key = MakeLsaString(SecretName)
        Try
            If password Is Nothing Then
                LsaDeletePrivateData(policy, key, IntPtr.Zero)
            Else
                Dim data = MakeLsaString(password)
                Try
                    st = LsaStorePrivateData(policy, key, data)
                    If st <> 0 Then Throw New System.ComponentModel.Win32Exception(LsaNtStatusToWinError(st))
                Finally
                    Marshal.ZeroFreeGlobalAllocUnicode(data.Buffer)
                End Try
            End If
        Finally
            Marshal.FreeHGlobal(key.Buffer)
            LsaClose(policy)
        End Try
    End Sub

    ' ---------------------------------------------------------------- helpers
    Friend Function Hklm() As RegistryKey
        Return RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64)
    End Function

    Friend Function IsInstalled() As Boolean
        Using k = Hklm().OpenSubKey("SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\" & Clsid)
            Return k IsNot Nothing AndAlso File.Exists(DllTarget)
        End Using
    End Function

    Friend Function HashPin(pin As String, saltHex As String) As String
        Dim salt(saltHex.Length \ 2 - 1) As Byte
        For i = 0 To salt.Length - 1
            salt(i) = Convert.ToByte(saltHex.Substring(i * 2, 2), 16)
        Next
        Using kdf As New Rfc2898DeriveBytes(Encoding.UTF8.GetBytes(pin), salt, 200000, HashAlgorithmName.SHA256)
            Return BitConverter.ToString(kdf.GetBytes(32)).Replace("-", "").ToLowerInvariant()
        End Using
    End Function

    Friend Function RunHidden(exe As String, args As String) As Integer
        Try
            Using p = Process.Start(New ProcessStartInfo(exe, args) With {.CreateNoWindow = True, .UseShellExecute = False})
                p.WaitForExit(30000)
                Return p.ExitCode
            End Using
        Catch
            Return -1
        End Try
    End Function

    ''' <summary>Finds QR Lock's account.json (same folder, or C:\QRLogin).</summary>
    Friend Function FindAccountFile() As String
        For Each f In {Path.Combine(SetupDir, "account.json"), "C:\QRLogin\account.json", Path.Combine(SetupDir, "..\account.json")}
            If File.Exists(f) Then Return Path.GetFullPath(f)
        Next
        Return Nothing
    End Function

    Friend Function ReadAccount(file As String) As Dictionary(Of String, Object)
        Try
            Dim d = New JavaScriptSerializer().Deserialize(Of Dictionary(Of String, Object))(IO.File.ReadAllText(file))
            If d IsNot Nothing AndAlso d.ContainsKey("salt") AndAlso d.ContainsKey("pin_hash") Then Return d
        Catch
        End Try
        Return Nothing
    End Function

    ' ---------------------------------------------------------------- XP-style sign-in background
    Friend Const AcrylicKey As String = "SOFTWARE\Policies\Microsoft\Windows\System"
    Friend ReadOnly BackgroundFiles As String() = {"XP-login-background-1920x1080.png", "XP-login-background-2560x1440.png"}

    Friend Sub InstallXpBackground(log As Action(Of String))
        Directory.CreateDirectory(InstallDir)
        For Each f In BackgroundFiles
            Dim src = Path.Combine(SetupDir, f)
            If File.Exists(src) Then File.Copy(src, Path.Combine(InstallDir, f), True) Else log("  " & f & " is missing next to the setup.")
        Next
        ' Windows 10 blurs the picture on the sign-in screen; this keeps it sharp like XP
        Using k = Hklm().CreateSubKey(AcrylicKey)
            k.SetValue("DisableAcrylicBackgroundOnLogon", 1, RegistryValueKind.DWord)
        End Using
    End Sub

    Friend Sub RemoveXpBackground()
        Using k = Hklm().OpenSubKey(AcrylicKey, True)
            If k IsNot Nothing Then k.DeleteValue("DisableAcrylicBackgroundOnLogon", False)
        End Using
        For Each f In BackgroundFiles
            Try
                Dim p = Path.Combine(InstallDir, f)
                If File.Exists(p) Then File.Delete(p)
            Catch
            End Try
        Next
    End Sub

    ' ---------------------------------------------------------------- install / uninstall
    Friend Function Install(name As String, domain As String, user As String, password As String,
                            salt As String, pinHash As String, devices As List(Of String),
                            removeOldTask As Boolean, useTpm As Boolean, log As Action(Of String)) As Boolean
        Dim source = Path.Combine(SetupDir, "QRLockCP.dll")
        If Not File.Exists(source) Then log("QRLockCP.dll is missing. Keep it in the same folder as this setup.") : Return False

        Dim stored = password
        If useTpm Then
            log("Protecting your Windows password with this PC's TPM...")
            Dim prot = TpmProtect.Protect(password, log)
            If prot IsNot Nothing Then
                stored = prot
                log("  OK - only this PC's TPM can unlock it.")
            Else
                log("  Using the normal Windows protection instead (like v1).")
            End If
        End If
        log("Saving it in a protected Windows secret...")
        SetSecret(stored)

        log("Saving name and remembered phones...")
        Using k = Hklm().CreateSubKey(SettingsKey)
            k.SetValue("Name", name)
            k.SetValue("Domain", domain)
            k.SetValue("User", user)
            k.DeleteValue("Salt", False)                       ' QR only: no PIN
            k.DeleteValue("PinHash", False)
            k.SetValue("Devices", devices.ToArray(), RegistryValueKind.MultiString)
            k.SetValue("Port", 8765, RegistryValueKind.DWord)
            k.SetValue("RefreshSeconds", 60, RegistryValueKind.DWord)
            k.SetValue("PinMax", 8, RegistryValueKind.DWord)
            k.SetValue("MaxPinTries", 5, RegistryValueKind.DWord)
            k.SetValue("PinCooldownSeconds", 60, RegistryValueKind.DWord)
            k.SetValue("Enabled", 1, RegistryValueKind.DWord)
        End Using

        log("Copying QRLockCP.dll to " & InstallDir & "...")
        Directory.CreateDirectory(InstallDir)
        If File.Exists(DllTarget) Then
            Dim old = DllTarget & ".old"
            Try
                If File.Exists(old) Then File.Delete(old)
            Catch
                old = DllTarget & "." & DateTime.Now.Ticks & ".old"
            End Try
            File.Move(DllTarget, old)                                         ' works even if the old one is in use
            MoveFileEx(old, Nothing, 4)                                       ' delete at next restart
        End If
        File.Copy(source, DllTarget, True)

        log("Adding the QR Login tile to the Windows login screen...")
        Using k = Hklm().CreateSubKey("SOFTWARE\Classes\CLSID\" & Clsid)
            k.SetValue("", "QR Login")
            Using s = k.CreateSubKey("InprocServer32")
                s.SetValue("", DllTarget)
                s.SetValue("ThreadingModel", "Apartment")
            End Using
        End Using
        Using k = Hklm().CreateSubKey("SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\" & Clsid)
            k.SetValue("", "QR Login")
        End Using

        log("Opening port 8765 in Windows Firewall (for your phone, home network only)...")
        RunHidden("netsh", "advfirewall firewall delete rule name=""QR Login""")
        RunHidden("netsh", "advfirewall firewall add rule name=""QR Login"" dir=in action=allow protocol=TCP localport=8765 remoteip=localsubnet")

        log("Turning off Windows auto-login (so the login screen shows)...")
        Using k = Hklm().OpenSubKey("SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon", True)
            If k IsNot Nothing Then
                k.SetValue("AutoAdminLogon", "0")
                k.DeleteValue("DefaultPassword", False)
            End If
        End Using
        Using k = Hklm().OpenSubKey("SOFTWARE\Microsoft\Windows NT\CurrentVersion\PasswordLess\Device", True)
            ' lets the "Users must enter a user name and password" option work again
            If k IsNot Nothing Then k.SetValue("DevicePasswordLessBuildVersion", 0, RegistryValueKind.DWord)
        End Using

        If removeOldTask Then
            log("Removing the old ""PC Lock"" startup task...")
            RunHidden("schtasks", "/delete /tn ""PC Lock"" /f")
        End If

        log("Writing the emergency restore file C:\QRLogin-RESTORE.cmd...")
        WriteRestoreFile()
        log("Done.")
        Return True
    End Function

    Friend Const SoundTask As String = "QR Login Sound"

    Private Function PowerShell(command As String, ByRef output As String) As Boolean
        Dim encoded = Convert.ToBase64String(Encoding.Unicode.GetBytes("$ErrorActionPreference = 'Stop'; " & command))
        Dim psi As New ProcessStartInfo("powershell.exe", "-NoProfile -ExecutionPolicy Bypass -EncodedCommand " & encoded) With {
            .UseShellExecute = False, .CreateNoWindow = True, .RedirectStandardOutput = True, .RedirectStandardError = True}
        Using p = Process.Start(psi)
            Dim o = p.StandardOutput.ReadToEnd() & p.StandardError.ReadToEnd()
            p.WaitForExit()
            output = o.Trim()
            Return p.ExitCode = 0
        End Using
    End Function

    ''' <summary>Copies the player + sound and makes a task that plays it at sign-in and unlock.</summary>
    Friend Sub InstallSound(wavFile As String, shutdownFile As String, account As String, log As Action(Of String))
        Dim player = Path.Combine(SetupDir, "QRLoginSound.exe")
        If Not File.Exists(player) Then log("  QRLoginSound.exe is missing - sound skipped.") : Return
        Directory.CreateDirectory(InstallDir)
        Dim target = Path.Combine(InstallDir, "QRLoginSound.exe")
        StopSoundProgram()                                    ' it keeps running in the background now
        File.Copy(player, target, True)
        CopyOrRemove(wavFile, Path.Combine(InstallDir, "startup.wav"))
        CopyOrRemove(shutdownFile, Path.Combine(InstallDir, "shutdown.wav"))
        Dim q = Function(t As String) t.Replace("'", "''")
        Dim output As String = Nothing
        Dim ok = PowerShell(
            $"$u = '{q(account)}'; " &
            $"$a = New-ScheduledTaskAction -Execute '{q(target)}'; " &
            "$t1 = New-ScheduledTaskTrigger -AtLogOn -User $u; " &
            "$cls = Get-CimClass -Namespace ROOT\Microsoft\Windows\TaskScheduler -ClassName MSFT_TaskSessionStateChangeTrigger; " &
            "$t2 = New-CimInstance -CimClass $cls -ClientOnly; $t2.StateChange = 8; $t2.UserId = $u; $t2.Enabled = $true; " &
            "$s = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew; " &
            "$p = New-ScheduledTaskPrincipal -UserId $u -LogonType Interactive -RunLevel Limited; " &
            $"Register-ScheduledTask -TaskName '{SoundTask}' -Action $a -Trigger $t1,$t2 -Settings $s -Principal $p -Force | Out-Null", output)
        log(If(ok, "  Sounds are set (startup: sign in / unlock, shutdown: shut down / restart / sign out).", "  Could not create the sound task: " & output))
    End Sub

    ''' <summary>Stops the background sound program (so it can be replaced or removed).</summary>
    Friend Sub StopSoundProgram()
        For Each p In Process.GetProcessesByName("QRLoginSound")
            Try
                p.Kill()
                p.WaitForExit(3000)
            Catch
            End Try
        Next
    End Sub

    ''' <summary>Copies a .wav into place, or removes the old one when none is chosen.</summary>
    Private Sub CopyOrRemove(source As String, target As String)
        If String.IsNullOrEmpty(source) Then
            If File.Exists(target) Then File.Delete(target)
        ElseIf Not String.Equals(Path.GetFullPath(source), target, StringComparison.OrdinalIgnoreCase) Then
            File.Copy(source, target, True)
        End If
    End Sub

    Friend Sub UninstallSound()
        RunHidden("schtasks", "/delete /tn """ & SoundTask & """ /f")
        StopSoundProgram()
        For Each f In {Path.Combine(InstallDir, "QRLoginSound.exe"), Path.Combine(InstallDir, "startup.wav"), Path.Combine(InstallDir, "shutdown.wav")}
            Try
                If File.Exists(f) Then File.Delete(f)
            Catch
            End Try
        Next
    End Sub

    Friend Sub WriteRestoreFile()
        Dim text =
"@echo off" & vbCrLf &
"rem ===================================================================" & vbCrLf &
"rem  EMERGENCY: turns QR Login off when you cannot sign in to Windows." & vbCrLf &
"rem  Run it from Windows Recovery: Troubleshoot > Advanced options >" & vbCrLf &
"rem  Command Prompt, then type:   C:\QRLogin-RESTORE.cmd" & vbCrLf &
"rem  (if C: is not Windows there, try D:\QRLogin-RESTORE.cmd)" & vbCrLf &
"rem ===================================================================" & vbCrLf &
"set D=%~d0" & vbCrLf &
"if exist ""%D%\Program Files\QRLock\QRLockCP.dll"" (" & vbCrLf &
"  ren ""%D%\Program Files\QRLock\QRLockCP.dll"" QRLockCP.dll.disabled" & vbCrLf &
"  echo QR Login is now OFF. Close this window and choose Continue to start Windows." & vbCrLf &
"  echo Sign in with your normal password, then run QRLoginSetup.exe and click Uninstall." & vbCrLf &
") else (" & vbCrLf &
"  echo QR Login was not found on %D%  - try the other drive letter, for example D:\QRLogin-RESTORE.cmd" & vbCrLf &
")" & vbCrLf &
"pause" & vbCrLf
        File.WriteAllText("C:\QRLogin-RESTORE.cmd", text, Encoding.ASCII)
    End Sub

    Friend Sub Uninstall(log As Action(Of String))
        log("Removing the QR Login tile from the login screen...")
        Hklm().DeleteSubKeyTree("SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\" & Clsid, False)
        Hklm().DeleteSubKeyTree("SOFTWARE\Classes\CLSID\" & Clsid, False)

        log("Deleting the saved Windows password...")
        Try
            SetSecret(Nothing)
        Catch ex As Exception
            log("  (could not delete the secret: " & ex.Message & ")")
        End Try

        log("Deleting the TPM key...")
        TpmProtect.DeleteKey()

        log("Deleting settings, phone names and login history...")
        Hklm().DeleteSubKeyTree(SettingsKey, False)
        Try
            Dim hist = Path.GetDirectoryName(HistoryFile())
            If Directory.Exists(hist) Then Directory.Delete(hist, True)
        Catch
        End Try

        log("Removing the firewall rule...")
        RunHidden("netsh", "advfirewall firewall delete rule name=""QR Login""")

        log("Removing the startup sound and the XP background setting...")
        UninstallSound()
        RemoveXpBackground()

        log("Deleting the program files...")
        For Each f In {DllTarget, DllTarget & ".disabled"}
            If File.Exists(f) Then
                Try
                    File.Delete(f)
                Catch
                    MoveFileEx(f, Nothing, 4)                                 ' in use: delete at next restart
                End Try
            End If
        Next
        Try
            If File.Exists("C:\QRLogin-RESTORE.cmd") Then File.Delete("C:\QRLogin-RESTORE.cmd")
        Catch
        End Try
        log("Done. The normal Windows login is back to how it was.")
    End Sub
End Module

' ============================================================================ window
Public Class SetupForm
    Inherits Form

    Private ReadOnly lblState As New Label()
    Private ReadOnly txtName As New TextBox()
    Private ReadOnly txtAccount As New TextBox()
    Private ReadOnly txtPassword As New TextBox()
    Private ReadOnly chkUseAccount As New CheckBox()
    Private ReadOnly chkTpm As New CheckBox()
    Private ReadOnly btnAddPhone As New Button()
    Private ReadOnly btnRemovePhones As New Button()
    Private ReadOnly chkOldTask As New CheckBox()
    Private ReadOnly chkSound As New CheckBox()
    Private ReadOnly txtSound As New TextBox()
    Private ReadOnly btnBrowse As New Button()
    Private ReadOnly chkShutdown As New CheckBox()
    Private ReadOnly txtShutdown As New TextBox()
    Private ReadOnly btnBrowse2 As New Button()
    Private ReadOnly chkXp As New CheckBox()
    Private ReadOnly btnInstall As New Button()
    Private ReadOnly btnUninstall As New Button()
    Private ReadOnly txtLog As New TextBox()
    Private accountFile As String
    Private account As Dictionary(Of String, Object)

    Public Sub New()
        Text = "QR Login Setup"
        Font = New Font("Segoe UI", 9.5F)
        FormBorderStyle = FormBorderStyle.FixedDialog
        MaximizeBox = False
        StartPosition = FormStartPosition.CenterScreen
        ClientSize = New Size(560, 752)
        BackColor = Color.White

        Dim header As New Label With {
            .Text = "  QR Login for the Windows login screen", .Dock = DockStyle.Top, .Height = 52,
            .BackColor = ColorTranslator.FromHtml("#0A3FBF"), .ForeColor = Color.White,
            .Font = New Font("Franklin Gothic Medium", 16.0F), .TextAlign = ContentAlignment.MiddleLeft}
        Controls.Add(header)

        Dim y = 64
        lblState.SetBounds(16, y, 528, 40)
        lblState.Font = New Font("Segoe UI", 9.5F, FontStyle.Bold)
        Controls.Add(lblState)
        y += 46

        AddRow("Name shown on the tile:", txtName, y) : y += 34
        AddRow("Windows account:", txtAccount, y) : y += 26
        Dim hint As New Label With {
            .Text = "Format: COMPUTER\user (as shown). Microsoft account: you can also use MicrosoftAccount\email.",
            .ForeColor = Color.DimGray, .Font = New Font("Segoe UI", 8.5F), .AutoSize = False}
        hint.SetBounds(190, y, 350, 32)
        Controls.Add(hint)
        y += 36
        txtPassword.UseSystemPasswordChar = True
        AddRow("Windows password:", txtPassword, y) : y += 40

        chkUseAccount.SetBounds(16, y, 528, 24)
        Controls.Add(chkUseAccount)
        chkTpm.SetBounds(16, y, 528, 24)                       ' v2 (uses the old QR Lock checkbox place)
        If TpmProtect.IsAvailable() Then
            chkTpm.Text = "Protect the saved password with this PC's TPM chip (recommended)"
            chkTpm.Checked = True
        Else
            chkTpm.Text = "Protect the saved password with the TPM (no TPM found on this PC)"
            chkTpm.Checked = False
            chkTpm.Enabled = False
        End If
        Controls.Add(chkTpm)
        chkTpm.BringToFront()
        y += 34

        chkOldTask.Text = "Remove the old ""PC Lock"" lock screen from startup (recommended)"
        chkOldTask.Checked = True
        chkOldTask.SetBounds(16, y, 528, 24)
        Controls.Add(chkOldTask)
        y += 30

        chkSound.Text = "Play startup sound when I sign in or unlock:"
        chkSound.SetBounds(16, y, 528, 24)
        AddHandler chkSound.CheckedChanged, Sub()
                                                txtSound.Enabled = chkSound.Checked
                                                btnBrowse.Enabled = chkSound.Checked
                                            End Sub
        Controls.Add(chkSound)
        y += 28
        txtSound.SetBounds(34, y, 420, 26)
        Controls.Add(txtSound)
        btnBrowse.Text = "Browse..."
        btnBrowse.SetBounds(460, y - 1, 84, 28)
        AddHandler btnBrowse.Click, Sub()
                                        Using d As New OpenFileDialog With {.Filter = "Sound (*.wav)|*.wav", .Title = "Choose the startup sound"}
                                            If d.ShowDialog(Me) = DialogResult.OK Then txtSound.Text = d.FileName
                                        End Using
                                    End Sub
        Controls.Add(btnBrowse)
        y += 34

        chkShutdown.Text = "Play shutdown sound when I shut down, restart or sign out:"
        chkShutdown.SetBounds(16, y, 528, 24)
        AddHandler chkShutdown.CheckedChanged, Sub()
                                                   txtShutdown.Enabled = chkShutdown.Checked
                                                   btnBrowse2.Enabled = chkShutdown.Checked
                                               End Sub
        Controls.Add(chkShutdown)
        y += 28
        txtShutdown.SetBounds(34, y, 420, 26)
        Controls.Add(txtShutdown)
        btnBrowse2.Text = "Browse..."
        btnBrowse2.SetBounds(460, y - 1, 84, 28)
        AddHandler btnBrowse2.Click, Sub()
                                         Using d As New OpenFileDialog With {.Filter = "Sound (*.wav)|*.wav", .Title = "Choose the shutdown sound"}
                                             If d.ShowDialog(Me) = DialogResult.OK Then txtShutdown.Text = d.FileName
                                         End Using
                                     End Sub
        Controls.Add(btnBrowse2)
        y += 34

        chkXp.Text = "XP-style sign-in background (sharp, not blurred)"
        chkXp.Checked = True
        chkXp.SetBounds(16, y, 528, 24)
        Controls.Add(chkXp)
        y += 36

        btnInstall.Text = "Install / Update"
        btnInstall.SetBounds(16, y, 160, 34)
        btnInstall.BackColor = ColorTranslator.FromHtml("#3C9A2E")
        btnInstall.ForeColor = Color.White
        btnInstall.FlatStyle = FlatStyle.Flat
        AddHandler btnInstall.Click, AddressOf DoInstall
        Controls.Add(btnInstall)
        btnUninstall.Text = "Uninstall"
        btnUninstall.SetBounds(186, y, 120, 34)
        AddHandler btnUninstall.Click, AddressOf DoUninstall
        Controls.Add(btnUninstall)
        btnAddPhone.Text = "Add phone..."
        btnAddPhone.SetBounds(316, y, 110, 34)
        AddHandler btnAddPhone.Click, AddressOf DoAddPhone
        Controls.Add(btnAddPhone)
        btnRemovePhones.Text = "Phones && history"
        btnRemovePhones.SetBounds(432, y, 112, 34)
        AddHandler btnRemovePhones.Click, AddressOf DoRemovePhones
        Controls.Add(btnRemovePhones)
        y += 44

        txtLog.Multiline = True
        txtLog.ReadOnly = True
        txtLog.ScrollBars = ScrollBars.Vertical
        txtLog.BackColor = ColorTranslator.FromHtml("#F4F6FB")
        txtLog.SetBounds(16, y, 528, ClientSize.Height - y - 12)
        Controls.Add(txtLog)

        ' defaults
        txtAccount.Text = Environment.MachineName & "\" & Environment.UserName
        accountFile = FindAccountFile()
        account = If(accountFile IsNot Nothing, ReadAccount(accountFile), Nothing)
        If account IsNot Nothing Then
            txtName.Text = If(account.ContainsKey("name"), CStr(account("name")), Environment.UserName)
            chkUseAccount.Text = "Also keep the remembered phones from QR Lock (" & accountFile & ")"
            chkUseAccount.Checked = True
        Else
            txtName.Text = Environment.UserName
            chkUseAccount.Text = "Keep remembered phones from QR Lock (account.json not found)"
            chkUseAccount.Enabled = False
        End If
        chkUseAccount.Visible = False                           ' old QR Lock phones cannot use the fingerprint app
        Dim wav = {Path.Combine(SetupDir, "startup.wav"), "C:\QRLogin\startup.wav", Path.Combine(InstallDir, "startup.wav")}.FirstOrDefault(Function(f) File.Exists(f))
        txtSound.Text = If(wav, "")
        chkSound.Checked = wav IsNot Nothing
        txtSound.Enabled = chkSound.Checked
        btnBrowse.Enabled = chkSound.Checked
        Dim off = {Path.Combine(SetupDir, "shutdown.wav"), "C:\QRLogin\shutdown.wav", Path.Combine(InstallDir, "shutdown.wav")}.FirstOrDefault(Function(f) File.Exists(f))
        txtShutdown.Text = If(off, "")
        chkShutdown.Checked = off IsNot Nothing
        txtShutdown.Enabled = chkShutdown.Checked
        btnBrowse2.Enabled = chkShutdown.Checked
        UpdateState()
        Log("Your normal Windows password tile ALWAYS stays on the login screen as a backup.")
        Log("Emergency help: see RESTORE-GUIDE.txt (Safe Mode or C:\QRLogin-RESTORE.cmd).")
    End Sub

    Private Sub AddRow(label As String, box As TextBox, y As Integer)
        Dim l As New Label With {.Text = label, .AutoSize = False, .TextAlign = ContentAlignment.MiddleLeft}
        l.SetBounds(16, y, 170, 26)
        Controls.Add(l)
        box.SetBounds(190, y, 350, 26)
        Controls.Add(box)
    End Sub

    Private Sub UpdateState()
        If IsInstalled() Then
            lblState.Text = "Status: INSTALLED - the QR Login tile is on the login screen."
            lblState.ForeColor = ColorTranslator.FromHtml("#2E8B1C")
        Else
            lblState.Text = "Status: not installed."
            lblState.ForeColor = Color.DimGray
        End If
        btnUninstall.Enabled = IsInstalled() OrElse Hklm().OpenSubKey(SettingsKey) IsNot Nothing
    End Sub

    Private Sub Log(text As String)
        txtLog.AppendText(text & Environment.NewLine)
        txtLog.Refresh()
    End Sub

    Private Sub DoInstall(sender As Object, e As EventArgs)
        txtLog.Clear()
        Dim acct = txtAccount.Text.Trim()
        Dim slash = acct.IndexOf("\"c)
        If slash <= 0 OrElse slash = acct.Length - 1 Then
            MessageBox.Show("Write the Windows account as COMPUTER\user.", Text, MessageBoxButtons.OK, MessageBoxIcon.Warning)
            Return
        End If
        Dim domain = acct.Substring(0, slash), user = acct.Substring(slash + 1)
        If txtPassword.Text = "" Then
            MessageBox.Show("Type your Windows password. QR Login needs it to sign you in.", Text, MessageBoxButtons.OK, MessageBoxIcon.Warning)
            Return
        End If

        Log("Checking the Windows password...")
        Dim err = CheckWindowsPassword(domain, user, txtPassword.Text)
        If err <> "" Then
            Log("  Windows says: " & err)
            If MessageBox.Show("Windows did not accept this account/password:" & vbCrLf & err & vbCrLf & vbCrLf &
                               "If the password is wrong, QR Login cannot sign you in (the normal password tile still works)." & vbCrLf &
                               "Save it anyway?", Text, MessageBoxButtons.YesNo, MessageBoxIcon.Warning) <> DialogResult.Yes Then Return
        Else
            Log("  OK")
        End If

        ' QR only (no PIN): keep the phones already remembered, plus QR Lock's phones if chosen
        Dim salt = "", pinHash = ""
        ' only phones added with the QR Login app (fingerprint key) can sign in now
        Dim devices = CurrentDevices()
        Log($"Remembered phones (fingerprint app): {devices.Count}.")
        If devices.Count = 0 Then Log("  After installing, click ""Add phone"" to add your phone with the QR Login app.")

        For Each pair In {New Object() {chkSound, txtSound}, New Object() {chkShutdown, txtShutdown}}
            If Not DirectCast(pair(0), CheckBox).Checked Then Continue For
            Dim wavPath = DirectCast(pair(1), TextBox).Text
            Try
                Using sp As New Media.SoundPlayer(wavPath)
                    sp.Load()                                     ' checks that Windows can play this .wav
                End Using
            Catch ex As Exception
                MessageBox.Show("This sound file cannot be played:" & vbCrLf & wavPath & vbCrLf & vbCrLf &
                                "Use a normal .wav file (PCM).", Text, MessageBoxButtons.OK, MessageBoxIcon.Warning)
                Return
            End Try
        Next

        If MessageBox.Show("Install QR Login on the Windows login screen?" & vbCrLf & vbCrLf &
                           "- The normal password tile stays as a backup." & vbCrLf &
                           "- Windows auto-login will be turned OFF so the login screen shows." & vbCrLf &
                           "- If anything goes wrong, see RESTORE-GUIDE.txt." & vbCrLf & vbCrLf &
                           "Tip: take a photo of RESTORE-GUIDE.txt with your phone first.",
                           Text, MessageBoxButtons.OKCancel, MessageBoxIcon.Question) <> DialogResult.OK Then Return
        Try
            Cursor = Cursors.WaitCursor
            If Install(txtName.Text.Trim(), domain, user, txtPassword.Text, salt, pinHash, devices, chkOldTask.Checked,
                       chkTpm.Checked AndAlso chkTpm.Enabled, AddressOf Log) Then
                If chkSound.Checked OrElse chkShutdown.Checked Then
                    Log("Setting up the startup / shutdown sounds...")
                    InstallSound(If(chkSound.Checked, txtSound.Text, ""), If(chkShutdown.Checked, txtShutdown.Text, ""), acct, AddressOf Log)
                Else
                    UninstallSound()
                End If
                If chkXp.Checked Then
                    Log("Adding the XP-style sign-in background...")
                    InstallXpBackground(AddressOf Log)
                    Dim pic = Path.Combine(InstallDir, BackgroundFiles(0))
                    Try
                        Clipboard.SetText(pic)
                    Catch
                    End Try
                    MessageBox.Show("Last step for the XP background (Windows only lets YOU pick the picture):" & vbCrLf & vbCrLf &
                                    "1. In the Settings window that opens, set Background to ""Picture""." & vbCrLf &
                                    "2. Click ""Browse"", paste this path (already copied) in the File name box, press Enter:" & vbCrLf &
                                    "    " & pic & vbCrLf &
                                    "3. Scroll down and turn ON ""Show lock screen background picture on the sign-in screen"".",
                                    Text, MessageBoxButtons.OK, MessageBoxIcon.Information)
                    Try
                        Process.Start(New ProcessStartInfo("ms-settings:lockscreen") With {.UseShellExecute = True})
                    Catch
                    End Try
                Else
                    RemoveXpBackground()
                End If
                txtPassword.Clear()
                MessageBox.Show("QR Login is installed." & vbCrLf & vbCrLf &
                                "Press Win+L (or restart) to see the QR Login tile." & vbCrLf &
                                "Your normal password tile is still there as a backup.", Text, MessageBoxButtons.OK, MessageBoxIcon.Information)
            End If
        Catch ex As Exception
            Log("ERROR: " & ex.Message)
            MessageBox.Show("Install failed: " & ex.Message, Text, MessageBoxButtons.OK, MessageBoxIcon.Error)
        Finally
            Cursor = Cursors.Default
            UpdateState()
        End Try
    End Sub

    Private Function CurrentDevices() As List(Of String)
        Using k = Hklm().OpenSubKey(SettingsKey)
            Dim arr = If(k Is Nothing, Nothing, TryCast(k.GetValue("Devices"), String()))
            ' old browser-cookie phones (from QR Lock) are dropped: only fingerprint-app keys ("ec:...") count
            Return New List(Of String)(If(arr, New String() {}).Where(Function(d) d.StartsWith("ec:")))
        End Using
    End Function

    Private Sub DoAddPhone(sender As Object, e As EventArgs)
        Using f As New PairForm()
            f.ShowDialog(Me)
            If f.PhonesAdded > 0 Then Log($"Phone added. Remembered phones: {CurrentDevices().Count}.")
        End Using
        UpdateState()
    End Sub

    Private Sub DoRemovePhones(sender As Object, e As EventArgs)
        Using f As New ManageForm()
            f.ShowDialog(Me)
            If f.Changed Then Log($"Phones changed. Phones that can sign in: {CurrentDevices().Count}.")
        End Using
        UpdateState()
    End Sub

    Private Sub DoUninstall(sender As Object, e As EventArgs)
        If MessageBox.Show("Remove QR Login from the Windows login screen?", Text, MessageBoxButtons.YesNo, MessageBoxIcon.Question) <> DialogResult.Yes Then Return
        txtLog.Clear()
        Try
            Uninstall(AddressOf Log)
            Log("")
            Log("Note: Windows auto-login stays off. To turn it back on: Win+R > netplwiz.")
        Catch ex As Exception
            Log("ERROR: " & ex.Message)
        End Try
        UpdateState()
    End Sub
End Class

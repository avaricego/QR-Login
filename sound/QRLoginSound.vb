' ============================================================================
'  QRLoginSound.vb - startup and shutdown sounds for QR Login. No window.
'
'  Started by the "QR Login Sound" task when you sign in. Then it:
'   - plays startup.wav once you are really signed in (unlocked + desktop showing)
'   - stays running quietly and plays startup.wav again every time you unlock
'   - plays shutdown.wav when you shut down, restart or sign out
'     (holds Windows for a moment so the sound can finish, like Windows XP)
'  Both .wav files are read from this program's own folder.
' ============================================================================
Imports System.Media
Imports System.Runtime.InteropServices
Imports System.Threading
Imports System.Windows.Forms

Module SoundProgram
    <DllImport("user32.dll", CharSet:=CharSet.Unicode)> Private Function FindWindow(cls As String, title As String) As IntPtr
    End Function
    <DllImport("user32.dll")> Private Function IsWindowVisible(hWnd As IntPtr) As Boolean
    End Function
    <DllImport("user32.dll")> Private Function OpenInputDesktop(flags As Integer, inherit As Boolean, access As Integer) As IntPtr
    End Function
    <DllImport("user32.dll")> Private Function CloseDesktop(h As IntPtr) As Boolean
    End Function
    <DllImport("user32.dll", CharSet:=CharSet.Unicode)> Private Function GetUserObjectInformation(h As IntPtr, index As Integer, info As StringBuilder, length As Integer, ByRef needed As Integer) As Boolean
    End Function
    <DllImport("wtsapi32.dll", SetLastError:=True)> Private Function WTSQuerySessionInformation(server As IntPtr, sessionId As Integer, infoClass As Integer, ByRef buffer As IntPtr, ByRef bytes As Integer) As Boolean
    End Function
    <DllImport("wtsapi32.dll")> Private Sub WTSFreeMemory(memory As IntPtr)
    End Sub
    <DllImport("wtsapi32.dll")> Friend Function WTSRegisterSessionNotification(hWnd As IntPtr, flags As Integer) As Boolean
    End Function
    <DllImport("user32.dll", CharSet:=CharSet.Unicode)> Friend Function ShutdownBlockReasonCreate(hWnd As IntPtr, reason As String) As Boolean
    End Function
    <DllImport("user32.dll")> Friend Function ShutdownBlockReasonDestroy(hWnd As IntPtr) As Boolean
    End Function
    <DllImport("kernel32.dll")> Private Function SetProcessShutdownParameters(level As Integer, flags As Integer) As Boolean
    End Function

    Friend ReadOnly Folder As String = AppDomain.CurrentDomain.BaseDirectory
    Friend ReadOnly StartupWav As String = Path.Combine(Folder, "startup.wav")
    Friend ReadOnly ShutdownWav As String = Path.Combine(Folder, "shutdown.wav")
    Private ReadOnly playLock As New Object()
    Friend startupBusy As Integer                                      ' 1 while a startup sound is waiting/playing

    ''' <summary>True only when Windows says this session is unlocked (not at the login/lock screen).</summary>
    Private Function SessionIsUnlocked() As Boolean
        Dim buffer As IntPtr
        Dim bytes As Integer
        ' -1 = this session, 25 = WTSSessionInfoEx
        If Not WTSQuerySessionInformation(IntPtr.Zero, -1, 25, buffer, bytes) Then Return True
        Try
            If bytes < 20 Then Return True
            Return Marshal.ReadInt32(buffer, 16) <> 0                  ' SessionFlags: 0 = locked, 1 = unlocked
        Finally
            WTSFreeMemory(buffer)
        End Try
    End Function

    ''' <summary>True when the user's normal desktop (not the login/lock screen) is showing.</summary>
    Private Function DesktopIsShowing() As Boolean
        Dim tray = FindWindow("Shell_TrayWnd", Nothing)                 ' the taskbar
        If tray = IntPtr.Zero OrElse Not IsWindowVisible(tray) Then Return False
        Dim desk = OpenInputDesktop(0, False, &H1)                     ' DESKTOP_READOBJECTS
        If desk = IntPtr.Zero Then Return False                        ' login/lock screen is in front
        Try
            Dim name As New StringBuilder(64)
            Dim needed As Integer
            If Not GetUserObjectInformation(desk, 2, name, name.Capacity * 2, needed) Then Return False   ' UOI_NAME
            Return String.Equals(name.ToString(), "Default", StringComparison.OrdinalIgnoreCase)
        Finally
            CloseDesktop(desk)
        End Try
    End Function

    ''' <summary>Waits until you have really signed in or unlocked, then plays startup.wav.</summary>
    Friend Sub PlayStartupWhenReady()
        Dim okCount = 0
        While okCount < 2
            If SessionIsUnlocked() AndAlso DesktopIsShowing() Then okCount += 1 Else okCount = 0
            Thread.Sleep(500)
        End While
        Thread.Sleep(1500)                                             ' let the desktop finish drawing
        Play(StartupWav)
    End Sub

    ''' <summary>Starts one startup sound (ignored if one is already waiting or playing).</summary>
    Friend Sub StartStartupSound()
        If Interlocked.CompareExchange(startupBusy, 1, 0) <> 0 Then Return
        Dim t As New Thread(Sub()
                                Try
                                    PlayStartupWhenReady()
                                Finally
                                    Interlocked.Exchange(startupBusy, 0)
                                End Try
                            End Sub) With {.IsBackground = True}
        t.Start()
    End Sub

    Friend Sub Play(file As String)
        If Not IO.File.Exists(file) Then Return
        SyncLock playLock                                              ' never two sounds at once
            Try
                Using player As New SoundPlayer(file)
                    player.PlaySync()
                End Using
            Catch
                ' not a playable .wav - stay quiet
            End Try
        End SyncLock
    End Sub

    <STAThread>
    Sub Main()
        Dim first As Boolean
        Using instanceLock = New Mutex(True, "Local\QRLoginSound_SingleInstance", first)
            If Not first Then Return                                   ' already running: it handles everything
            SetProcessShutdownParameters(&H3FF, 0)                     ' hear about shutdown first, while the desktop is still up
            StartStartupSound()
            Using listener As New SessionListener()
                Application.Run()                                      ' wait for unlock / shutdown messages
            End Using
        End Using
    End Sub
End Module

''' <summary>Invisible window that hears "unlocked" and "shutting down" from Windows.</summary>
Friend Class SessionListener
    Inherits NativeWindow
    Implements IDisposable

    Private Const WM_QUERYENDSESSION As Integer = &H11
    Private Const WM_ENDSESSION As Integer = &H16
    Private Const WM_WTSSESSION_CHANGE As Integer = &H2B1
    Private Const WTS_SESSION_UNLOCK As Integer = &H8
    Private shutdownPlayed As Boolean

    Public Sub New()
        CreateHandle(New CreateParams With {.Caption = "QRLoginSound"})   ' hidden top-level window
        WTSRegisterSessionNotification(Handle, 0)                        ' 0 = this session only
    End Sub

    Protected Overrides Sub WndProc(ByRef m As Message)
        Select Case m.Msg
            Case WM_QUERYENDSESSION
                If Not shutdownPlayed AndAlso File.Exists(ShutdownWav) Then
                    shutdownPlayed = True
                    ShutdownBlockReasonCreate(Handle, "Playing the shutdown sound...")
                    Play(ShutdownWav)                                    ' Windows waits while this plays
                    ShutdownBlockReasonDestroy(Handle)
                End If
                m.Result = New IntPtr(1)                                 ' OK to shut down
                Return
            Case WM_ENDSESSION
                If m.WParam <> IntPtr.Zero Then Application.ExitThread()
            Case WM_WTSSESSION_CHANGE
                If m.WParam.ToInt32() = WTS_SESSION_UNLOCK Then StartStartupSound()
        End Select
        MyBase.WndProc(m)
    End Sub

    Public Sub Dispose() Implements IDisposable.Dispose
        DestroyHandle()
    End Sub
End Class

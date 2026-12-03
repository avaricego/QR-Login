' ============================================================================
'  Pairing.vb - "Add phone" window. Shows a one-time QR code. The phone opens it,
'  downloads the QR Login app (QRLogin.apk next to this setup) if needed, and the
'  app sends its fingerprint-protected public key. Only that key can sign in.
'  Runs a small web server on port 8765 only while this window is open.
' ============================================================================
Imports System.Drawing
Imports System.Net
Imports System.Net.Sockets
Imports System.Threading
Imports System.Windows.Forms
Imports Microsoft.Win32

Public Class PairForm
    Inherits Form

    Private ReadOnly picQr As New PictureBox()
    Private ReadOnly lblStatus As New Label()
    Private listener As TcpListener
    Private token As String
    Private isClosing As Boolean
    Public PhonesAdded As Integer

    Public Sub New()
        Text = "Add phone - QR Login"
        Font = New Font("Segoe UI", 10.0F)
        FormBorderStyle = FormBorderStyle.FixedDialog
        MaximizeBox = False : MinimizeBox = False
        StartPosition = FormStartPosition.CenterParent
        ClientSize = New Size(420, 540)
        BackColor = Color.White

        Dim header As New Label With {
            .Text = "  Add a phone", .Dock = DockStyle.Top, .Height = 46,
            .BackColor = ColorTranslator.FromHtml("#0A3FBF"), .ForeColor = Color.White,
            .Font = New Font("Franklin Gothic Medium", 15.0F), .TextAlign = ContentAlignment.MiddleLeft}
        Controls.Add(header)
        Dim info As New Label With {
            .Text = "Connect the phone to the SAME Wi-Fi as this PC, scan this QR code with the phone camera, then follow the steps on the phone.",
            .AutoSize = False, .TextAlign = ContentAlignment.MiddleCenter}
        info.SetBounds(20, 56, 380, 48)
        Controls.Add(info)
        picQr.SetBounds(60, 110, 300, 300)
        picQr.SizeMode = PictureBoxSizeMode.Zoom
        Controls.Add(picQr)
        lblStatus.AutoSize = False
        lblStatus.TextAlign = ContentAlignment.MiddleCenter
        lblStatus.SetBounds(20, 418, 380, 60)
        Controls.Add(lblStatus)
        Dim btnClose As New Button With {.Text = "Close", .DialogResult = DialogResult.Cancel}
        btnClose.SetBounds(160, 490, 100, 34)
        Controls.Add(btnClose)
        CancelButton = btnClose
    End Sub

    Protected Overrides Sub OnShown(e As EventArgs)
        MyBase.OnShown(e)
        Dim ip = LocalIp()
        If ip.StartsWith("127.") Then
            ShowStatus("This PC is not connected to Wi-Fi/LAN.", Color.Firebrick)
            Return
        End If
        ' open the firewall for the phone (same rule the login screen uses)
        RunHidden("netsh", "advfirewall firewall delete rule name=""QR Login""")
        RunHidden("netsh", "advfirewall firewall add rule name=""QR Login"" dir=in action=allow protocol=TCP localport=8765")
        Try
            listener = New TcpListener(IPAddress.Any, 8765) With {.ExclusiveAddressUse = True}
            listener.Start()
        Catch ex As SocketException
            ShowStatus("Port 8765 is busy. Close other QR Lock programs and try again.", Color.Firebrick)
            Return
        End Try
        token = NewToken()
        Dim url = $"http://{ip}:8765/add?t={token}"
        picQr.Image = QrEncoder.ToBitmap(QrEncoder.Encode(url, QrEcc.Medium), 8, 4)
        ShowStatus("Waiting for your phone..." & vbCrLf & url, Color.DimGray)
        Dim t As New Thread(AddressOf AcceptLoop) With {.IsBackground = True}
        t.Start()
    End Sub

    Protected Overrides Sub OnFormClosed(e As FormClosedEventArgs)
        isClosing = True
        Try
            If listener IsNot Nothing Then listener.Stop()
        Catch
        End Try
        MyBase.OnFormClosed(e)
    End Sub

    Private Sub ShowStatus(text As String, color As Color)
        If InvokeRequired Then
            BeginInvoke(Sub() ShowStatus(text, color))
            Return
        End If
        lblStatus.Text = text
        lblStatus.ForeColor = color
    End Sub

    Private Shared Function NewToken() As String
        Dim b(15) As Byte
        Using rng = System.Security.Cryptography.RandomNumberGenerator.Create()
            rng.GetBytes(b)
        End Using
        Return Convert.ToBase64String(b).TrimEnd("="c).Replace("+"c, "-"c).Replace("/"c, "_"c)
    End Function

    Private Shared Function LocalIp() As String
        Try
            Using s As New Socket(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp)
                s.Connect("8.8.8.8", 80)                       ' no data is sent; just picks the right network
                Return DirectCast(s.LocalEndPoint, IPEndPoint).Address.ToString()
            End Using
        Catch
            Return "127.0.0.1"
        End Try
    End Function

    Private Sub AcceptLoop()
        While Not isClosing
            Try
                Using client = listener.AcceptTcpClient()
                    HandleClient(client)
                End Using
            Catch
                If isClosing Then Return
                Thread.Sleep(200)
            End Try
        End While
    End Sub

    Private Sub HandleClient(client As TcpClient)
        client.ReceiveTimeout = 5000
        client.SendTimeout = 15000
        Dim stream = client.GetStream()
        Dim buf(8191) As Byte
        Dim got = 0
        Dim headerEnd = -1
        While got < buf.Length
            Dim n = stream.Read(buf, got, buf.Length - got)
            If n <= 0 Then Exit While
            got += n
            headerEnd = Encoding.ASCII.GetString(buf, 0, got).IndexOf(vbCrLf & vbCrLf, StringComparison.Ordinal)
            If headerEnd >= 0 Then Exit While
        End While
        If headerEnd < 0 Then Return
        Dim head = Encoding.ASCII.GetString(buf, 0, headerEnd)
        Dim lines = head.Split({vbCrLf}, StringSplitOptions.None)
        Dim firstLine = lines(0).Split(" "c)
        If firstLine.Length < 2 Then Return
        Dim method = firstLine(0)
        Dim target = firstLine(1)
        Dim q = target.IndexOf("?"c)
        Dim path = If(q >= 0, target.Substring(0, q), target)
        Dim query = If(q >= 0, target.Substring(q + 1), "")

        ' body (for POST /register)
        Dim contentLength = 0
        For Each l In lines
            If l.StartsWith("Content-Length:", StringComparison.OrdinalIgnoreCase) Then Integer.TryParse(l.Substring(15).Trim(), contentLength)
        Next
        If contentLength < 0 OrElse contentLength > 4000 Then Return
        Dim bodyStart = headerEnd + 4
        While got - bodyStart < contentLength AndAlso got < buf.Length
            Dim n = stream.Read(buf, got, buf.Length - got)
            If n <= 0 Then Exit While
            got += n
        End While
        Dim form = Encoding.ASCII.GetString(buf, bodyStart, Math.Max(0, Math.Min(contentLength, got - bodyStart)))

        Dim ip = DirectCast(client.Client.LocalEndPoint, IPEndPoint).Address.ToString()
        Dim host = ip & ":8765"
        Dim tokenNow = token

        If method = "GET" AndAlso path = "/app.apk" Then
            SendApk(stream)
            Return
        End If

        If method = "POST" AndAlso path = "/register" Then
            SendText(stream, Register(FormValue(form, "t"), FormValue(form, "pub"), FormValue(form, "name")))
            Return
        End If

        Dim body As String
        If method = "GET" AndAlso path = "/add" AndAlso tokenNow IsNot Nothing AndAlso FormValue(query, "t") = tokenNow Then
            ShowStatus("Phone connected. Waiting for the QR Login app...", Color.DimGray)
            Dim intent = $"intent://{host}/add?t={tokenNow}#Intent;scheme=qrlogin;package=com.qrlogin.app;" &
                         $"S.browser_fallback_url=http%3A%2F%2F{ip}%3A8765%2Fapp.apk;end"
            body = "<h2>&#128241; Add this phone</h2>" &
                   "<p class='muted'><b>Step 1.</b> Install the QR Login app (only once).</p>" &
                   "<a class='btn gray' href='/app.apk'>&#11015; Download QR Login app</a>" &
                   "<p class='muted'>Open the downloaded file and tap Install. If asked, allow installing from this browser.</p>" &
                   "<p class='muted'><b>Step 2.</b> Come back here and tap (or open the app and scan the QR code on the PC):</p>" &
                   "<a class='btn' href='" & intent & "'>&#128070; Add with fingerprint app</a>"
        Else
            body = "<h2>&#8987; This code is not valid</h2><p class='muted'>Open QRLoginSetup.exe on the PC and click Add phone again.</p>"
        End If

        Dim page = "<!doctype html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>" &
                   "<title>QR Login</title><style>body{font-family:system-ui,sans-serif;background:#0f172a;color:#e2e8f0;margin:0;" &
                   "min-height:100vh;display:flex;align-items:center;justify-content:center}.card{background:#1e293b;padding:28px;" &
                   "border-radius:16px;width:85%;max-width:360px;text-align:center}.ok{color:#4ade80}.muted{color:#94a3b8;font-size:14px}" &
                   ".btn{display:block;font-size:18px;padding:16px;margin:12px 0;border-radius:12px;background:#3b82f6;color:#fff;" &
                   "text-decoration:none;font-weight:600}.gray{background:#475569}" &
                   "</style></head><body><div class='card'>" & body & "</div></body></html>"
        Send(stream, "200 OK", "text/html; charset=utf-8", Encoding.UTF8.GetBytes(page), Nothing)
    End Sub

    ''' <summary>The app sends its fingerprint-protected public key here (one time per phone).</summary>
    Private Function Register(t As String, pub As String, name As String) As String
        If token Is Nothing OrElse t <> token Then Return "ERR This code is not valid. Click Add phone on the PC again."
        Dim key As Byte()
        Try
            key = Convert.FromBase64String(pub)
        Catch
            Return "ERR Bad key."
        End Try
        If key.Length <> 64 Then Return "ERR Bad key."
        token = Nothing                                         ' one-time use
        AddDevice("ec:" & pub)
        SaveName(pub, name)                                     ' v2: shown in "Phones & history" and the login history
        PhonesAdded += 1
        ShowStatus("Phone added: " & If(String.IsNullOrWhiteSpace(name), "phone", name.Trim()) & vbCrLf &
                   "It can now sign in with QR + fingerprint.", Color.ForestGreen)
        BeginInvoke(Sub()
                        picQr.Image = Nothing
                        Dim closer As New Windows.Forms.Timer With {.Interval = 3000}
                        AddHandler closer.Tick, Sub()
                                                    closer.Stop()
                                                    Close()
                                                End Sub
                        closer.Start()
                    End Sub)
        Return "OK"
    End Function

    Private Sub SendApk(stream As NetworkStream)
        Dim apk = IO.Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "QRLogin.apk")
        If Not IO.File.Exists(apk) Then
            Send(stream, "404 Not Found", "text/plain; charset=utf-8",
                 Encoding.UTF8.GetBytes("QRLogin.apk is missing. Keep it in the same folder as QRLoginSetup.exe."), Nothing)
            Return
        End If
        ShowStatus("Phone is downloading the QR Login app...", Color.DimGray)
        Send(stream, "200 OK", "application/vnd.android.package-archive", IO.File.ReadAllBytes(apk),
             "Content-Disposition: attachment; filename=""QRLogin.apk""")
    End Sub

    Private Shared Sub SendText(stream As NetworkStream, text As String)
        Send(stream, "200 OK", "text/plain; charset=utf-8", Encoding.UTF8.GetBytes(text), Nothing)
    End Sub

    Private Shared Sub Send(stream As NetworkStream, status As String, type As String, data As Byte(), extra As String)
        Dim headers = "HTTP/1.1 " & status & vbCrLf & "Content-Type: " & type & vbCrLf &
                      "Cache-Control: no-store" & vbCrLf & "Connection: close" & vbCrLf &
                      If(extra IsNot Nothing, extra & vbCrLf, "") &
                      "Content-Length: " & data.Length & vbCrLf & vbCrLf
        Dim h = Encoding.ASCII.GetBytes(headers)
        stream.Write(h, 0, h.Length)
        stream.Write(data, 0, data.Length)
        stream.Flush()
    End Sub

    Private Shared Function FormValue(form As String, key As String) As String
        For Each pair In form.Split("&"c)
            Dim eq = pair.IndexOf("="c)
            Dim k = If(eq >= 0, pair.Substring(0, eq), pair)
            If Uri.UnescapeDataString(k.Replace("+"c, " "c)) = key Then
                Return If(eq >= 0, Uri.UnescapeDataString(pair.Substring(eq + 1).Replace("+"c, " "c)), "")
            End If
        Next
        Return ""
    End Function

    ''' <summary>Adds the phone's public key to the remembered phones in the registry.</summary>
    Private Shared Sub AddDevice(entry As String)
        Using k = Hklm().CreateSubKey(SettingsKey)
            Dim list = New List(Of String)(If(TryCast(k.GetValue("Devices"), String()), New String() {}))
            If Not list.Contains(entry) Then list.Add(entry)
            k.SetValue("Devices", list.ToArray(), RegistryValueKind.MultiString)
        End Using
    End Sub
End Class

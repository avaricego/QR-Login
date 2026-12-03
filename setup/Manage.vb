' ============================================================================
'  Manage.vb - QR Login v2: "Phones & history" window.
'   - lists the phones that can sign in (by the name the phone sent when it was added)
'   - remove one phone, or all of them
'   - shows the login history the login tile writes to C:\ProgramData\QRLogin\history.log
' ============================================================================
Imports System.Drawing
Imports System.Security.Cryptography
Imports System.Windows.Forms
Imports Microsoft.Win32

Public Module PhoneStore
    Friend Const NamesKey As String = "SOFTWARE\QRLock\DeviceNames"

    Friend Class PhoneEntry
        Public Entry As String      ' "ec:<base64 public key>"
        Public Name As String
        Public Overrides Function ToString() As String
            Return Name
        End Function
    End Class

    ''' <summary>Same as the login tile: first 16 hex chars of SHA-256 of the public key text.</summary>
    Friend Function NameKey(pub As String) As String
        Using sha = SHA256.Create()
            Dim h = sha.ComputeHash(Encoding.UTF8.GetBytes(pub))
            Return BitConverter.ToString(h).Replace("-", "").ToLowerInvariant().Substring(0, 16)
        End Using
    End Function

    Friend Sub SaveName(pub As String, name As String)
        Dim clean = If(String.IsNullOrWhiteSpace(name), "Phone", name.Trim())
        If clean.Length > 60 Then clean = clean.Substring(0, 60)
        clean = clean.Replace(vbCr, " ").Replace(vbLf, " ")
        Using k = Hklm().CreateSubKey(NamesKey)
            k.SetValue(NameKey(pub), clean & " (added " & DateTime.Now.ToString("yyyy-MM-dd") & ")")
        End Using
    End Sub

    Friend Function Phones() As List(Of PhoneEntry)
        Dim list As New List(Of PhoneEntry)
        Dim arr As String()
        Using k = Hklm().OpenSubKey(SettingsKey)
            arr = If(k Is Nothing, Nothing, TryCast(k.GetValue("Devices"), String()))
        End Using
        Using names = Hklm().OpenSubKey(NamesKey)
            For Each d In If(arr, New String() {})
                If Not d.StartsWith("ec:") Then Continue For
                Dim pub = d.Substring(3)
                Dim n = If(names Is Nothing, Nothing, TryCast(names.GetValue(NameKey(pub)), String))
                If String.IsNullOrEmpty(n) Then n = "Phone (key " & pub.Substring(0, Math.Min(8, pub.Length)) & "...)"
                list.Add(New PhoneEntry With {.Entry = d, .Name = n})
            Next
        End Using
        Return list
    End Function

    Friend Sub RemovePhone(entry As String)
        Using k = Hklm().CreateSubKey(SettingsKey)
            Dim list = New List(Of String)(If(TryCast(k.GetValue("Devices"), String()), New String() {}))
            list.Remove(entry)
            k.SetValue("Devices", list.ToArray(), RegistryValueKind.MultiString)
        End Using
        If entry.StartsWith("ec:") Then
            Using names = Hklm().OpenSubKey(NamesKey, True)
                If names IsNot Nothing Then names.DeleteValue(NameKey(entry.Substring(3)), False)
            End Using
        End If
    End Sub

    Friend Function HistoryFile() As String
        Return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), "QRLogin", "history.log")
    End Function

    ''' <summary>Last lines of the login history, newest first.</summary>
    Friend Function HistoryLines(max As Integer) As List(Of String)
        Dim lines As New List(Of String)
        Try
            If File.Exists(HistoryFile()) Then
                Dim all = File.ReadAllLines(HistoryFile())
                For i = all.Length - 1 To Math.Max(0, all.Length - max) Step -1
                    If all(i).Trim() <> "" Then lines.Add(all(i))
                Next
            End If
        Catch
        End Try
        Return lines
    End Function
End Module

Public Class ManageForm
    Inherits Form

    Private ReadOnly lstPhones As New ListBox()
    Private ReadOnly txtHistory As New TextBox()
    Public Property Changed As Boolean

    Public Sub New()
        Text = "Phones & login history"
        Font = New Font("Segoe UI", 9.5F)
        FormBorderStyle = FormBorderStyle.FixedDialog
        MaximizeBox = False
        MinimizeBox = False
        StartPosition = FormStartPosition.CenterParent
        ClientSize = New Size(560, 520)
        BackColor = Color.White

        Dim l1 As New Label With {.Text = "Phones that can sign in to this PC:", .Font = New Font("Segoe UI", 9.5F, FontStyle.Bold)}
        l1.SetBounds(14, 12, 530, 22)
        Controls.Add(l1)
        lstPhones.SetBounds(14, 38, 390, 120)
        Controls.Add(lstPhones)

        Dim btnRemove As New Button With {.Text = "Remove this phone"}
        btnRemove.SetBounds(412, 38, 134, 34)
        AddHandler btnRemove.Click, AddressOf RemoveOne
        Controls.Add(btnRemove)
        Dim btnRemoveAll As New Button With {.Text = "Remove all"}
        btnRemoveAll.SetBounds(412, 78, 134, 34)
        AddHandler btnRemoveAll.Click, AddressOf RemoveAll
        Controls.Add(btnRemoveAll)

        Dim tip As New Label With {
            .Text = "Lost a phone? Remove it here. It cannot sign in anymore, even with the fingerprint.",
            .ForeColor = Color.DimGray, .Font = New Font("Segoe UI", 8.5F)}
        tip.SetBounds(14, 162, 530, 20)
        Controls.Add(tip)

        Dim l2 As New Label With {.Text = "Login history (newest first):", .Font = New Font("Segoe UI", 9.5F, FontStyle.Bold)}
        l2.SetBounds(14, 194, 530, 22)
        Controls.Add(l2)
        txtHistory.Multiline = True
        txtHistory.ReadOnly = True
        txtHistory.ScrollBars = ScrollBars.Both
        txtHistory.WordWrap = False
        txtHistory.Font = New Font("Consolas", 9.0F)
        txtHistory.BackColor = Color.FromArgb(245, 247, 252)
        txtHistory.SetBounds(14, 220, 532, 250)
        Controls.Add(txtHistory)

        Dim btnClose As New Button With {.Text = "Close", .DialogResult = DialogResult.OK}
        btnClose.SetBounds(446, 478, 100, 32)
        Controls.Add(btnClose)
        AcceptButton = btnClose
        Refill()
    End Sub

    Private Sub Refill()
        lstPhones.Items.Clear()
        For Each p In Phones()
            lstPhones.Items.Add(p)
        Next
        If lstPhones.Items.Count = 0 Then lstPhones.Items.Add("(no phones yet - use ""Add phone..."")")
        Dim lines = HistoryLines(200)
        txtHistory.Text = If(lines.Count = 0,
            "(no QR logins yet)" & vbCrLf & vbCrLf & "OK = signed in, FAILED = refused, LOCKED = too many wrong tries.",
            String.Join(vbCrLf, lines))
    End Sub

    Private Sub RemoveOne(sender As Object, e As EventArgs)
        Dim p = TryCast(lstPhones.SelectedItem, PhoneEntry)
        If p Is Nothing Then
            MessageBox.Show("Click a phone in the list first.", Text, MessageBoxButtons.OK, MessageBoxIcon.Information)
            Return
        End If
        If MessageBox.Show("Remove """ & p.Name & """?" & vbCrLf & vbCrLf & "It will not be able to sign in until you add it again.",
                           Text, MessageBoxButtons.YesNo, MessageBoxIcon.Warning) <> DialogResult.Yes Then Return
        RemovePhone(p.Entry)
        Changed = True
        Refill()
    End Sub

    Private Sub RemoveAll(sender As Object, e As EventArgs)
        Dim list = Phones()
        If list.Count = 0 Then Return
        If MessageBox.Show($"Remove all {list.Count} phone(s)?", Text, MessageBoxButtons.YesNo, MessageBoxIcon.Warning) <> DialogResult.Yes Then Return
        For Each p In list
            RemovePhone(p.Entry)
        Next
        Changed = True
        Refill()
    End Sub
End Class

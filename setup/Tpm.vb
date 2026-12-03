' ============================================================================
'  Tpm.vb - QR Login v2: protects the saved Windows password with this PC's TPM.
'
'  An RSA key is made INSIDE the TPM ("Microsoft Platform Crypto Provider", machine key
'  "QRLoginPasswordKey"). The password is encrypted with it and saved as "TPMo:<base64>"
'  in the LSA secret. Only this PC's TPM can decrypt it (the private key cannot leave the TPM),
'  so a copy of the disk or of the secret is useless on another PC.
'  No TPM? Setup falls back to the normal LSA secret (v1 behaviour).
' ============================================================================
Imports System.Runtime.InteropServices
Imports System.Text

Public Module TpmProtect
    Friend Const KeyName As String = "QRLoginPasswordKey"
    Private Const Provider As String = "Microsoft Platform Crypto Provider"
    Private Const NCRYPT_MACHINE_KEY_FLAG As Integer = &H20
    Private Const NCRYPT_OVERWRITE_KEY_FLAG As Integer = &H80
    Private Const NCRYPT_SILENT_FLAG As Integer = &H40
    Private Const NCRYPT_PAD_PKCS1_FLAG As Integer = &H2
    Private Const NCRYPT_PAD_OAEP_FLAG As Integer = &H4

    <StructLayout(LayoutKind.Sequential)>
    Private Structure BCRYPT_OAEP_PADDING_INFO
        Public pszAlgId As IntPtr
        Public pbLabel As IntPtr
        Public cbLabel As Integer
    End Structure

    <DllImport("ncrypt.dll", CharSet:=CharSet.Unicode)>
    Private Function NCryptOpenStorageProvider(ByRef prov As IntPtr, name As String, flags As Integer) As Integer
    End Function
    <DllImport("ncrypt.dll", CharSet:=CharSet.Unicode)>
    Private Function NCryptOpenKey(prov As IntPtr, ByRef key As IntPtr, name As String, spec As Integer, flags As Integer) As Integer
    End Function
    <DllImport("ncrypt.dll", CharSet:=CharSet.Unicode)>
    Private Function NCryptCreatePersistedKey(prov As IntPtr, ByRef key As IntPtr, alg As String, name As String, spec As Integer, flags As Integer) As Integer
    End Function
    <DllImport("ncrypt.dll", CharSet:=CharSet.Unicode)>
    Private Function NCryptSetProperty(obj As IntPtr, prop As String, ByRef value As Integer, size As Integer, flags As Integer) As Integer
    End Function
    <DllImport("ncrypt.dll")>
    Private Function NCryptFinalizeKey(key As IntPtr, flags As Integer) As Integer
    End Function
    <DllImport("ncrypt.dll")>
    Private Function NCryptEncrypt(key As IntPtr, input As Byte(), inputSize As Integer, padding As IntPtr,
                                   output As Byte(), outputSize As Integer, ByRef result As Integer, flags As Integer) As Integer
    End Function
    <DllImport("ncrypt.dll")>
    Private Function NCryptDecrypt(key As IntPtr, input As Byte(), inputSize As Integer, padding As IntPtr,
                                   output As Byte(), outputSize As Integer, ByRef result As Integer, flags As Integer) As Integer
    End Function
    <DllImport("ncrypt.dll")>
    Private Function NCryptDeleteKey(key As IntPtr, flags As Integer) As Integer
    End Function
    <DllImport("ncrypt.dll")>
    Private Function NCryptFreeObject(obj As IntPtr) As Integer
    End Function

    ''' <summary>True if this PC has a TPM that Windows can use for keys.</summary>
    Friend Function IsAvailable() As Boolean
        Try
            Dim prov As IntPtr
            If NCryptOpenStorageProvider(prov, Provider, 0) <> 0 Then Return False
            NCryptFreeObject(prov)
            Return True
        Catch
            Return False                                    ' ncrypt.dll missing (not Windows) etc.
        End Try
    End Function

    ''' <summary>
    ''' Encrypts the password with the TPM and checks that it decrypts again.
    ''' Returns "TPMo:..." / "TPMp:..." or Nothing when the TPM cannot be used (reason is logged).
    ''' </summary>
    Friend Function Protect(password As String, log As Action(Of String)) As String
        Dim plain = Encoding.Unicode.GetBytes(password)            ' UTF-16, like the login tile expects
        Try
            If Not IsAvailable() Then log("  No TPM found on this PC.") : Return Nothing
            Dim prov As IntPtr
            NCryptOpenStorageProvider(prov, Provider, 0)
            Try
                For attempt = 1 To 2                                ' 2nd try: make a fresh key
                    Dim key = OpenOrCreateKey(prov, attempt = 2, log)
                    If key = IntPtr.Zero Then Continue For
                    Try
                        For Each oaep In {True, False}              ' OAEP-SHA256 first, PKCS#1 if the TPM refuses it
                            Dim cipher = Crypt(key, plain, oaep, True)
                            If cipher Is Nothing Then Continue For
                            Dim back = Crypt(key, cipher, oaep, False)
                            Dim same = back IsNot Nothing AndAlso back.SequenceEqual(plain)
                            If back IsNot Nothing Then Array.Clear(back, 0, back.Length)
                            If same Then Return If(oaep, "TPMo:", "TPMp:") & Convert.ToBase64String(cipher)
                        Next
                    Finally
                        NCryptFreeObject(key)
                    End Try
                Next
                log("  The TPM could not encrypt the password (password too long, or TPM not ready).")
                Return Nothing
            Finally
                NCryptFreeObject(prov)
            End Try
        Catch ex As Exception
            log("  TPM error: " & ex.Message)
            Return Nothing
        Finally
            Array.Clear(plain, 0, plain.Length)
        End Try
    End Function

    Private Function OpenOrCreateKey(prov As IntPtr, fresh As Boolean, log As Action(Of String)) As IntPtr
        Dim key As IntPtr
        If Not fresh AndAlso NCryptOpenKey(prov, key, KeyName, 0, NCRYPT_MACHINE_KEY_FLAG Or NCRYPT_SILENT_FLAG) = 0 Then Return key
        If NCryptCreatePersistedKey(prov, key, "RSA", KeyName, 0, NCRYPT_MACHINE_KEY_FLAG Or NCRYPT_OVERWRITE_KEY_FLAG) <> 0 Then
            log("  Could not make a key in the TPM.")
            Return IntPtr.Zero
        End If
        Dim bits = 2048
        NCryptSetProperty(key, "Length", bits, 4, 0)
        If NCryptFinalizeKey(key, NCRYPT_SILENT_FLAG) <> 0 Then
            NCryptFreeObject(key)
            log("  The TPM did not finish making the key.")
            Return IntPtr.Zero
        End If
        log("  Made a new key inside the TPM.")
        Return key
    End Function

    Private Function Crypt(key As IntPtr, data As Byte(), oaep As Boolean, encrypt As Boolean) As Byte()
        Dim info As New BCRYPT_OAEP_PADDING_INFO With {.pszAlgId = Marshal.StringToHGlobalUni("SHA256")}
        Dim pInfo = IntPtr.Zero
        Try
            If oaep Then
                pInfo = Marshal.AllocHGlobal(Marshal.SizeOf(info))
                Marshal.StructureToPtr(info, pInfo, False)
            End If
            Dim flags = If(oaep, NCRYPT_PAD_OAEP_FLAG, NCRYPT_PAD_PKCS1_FLAG) Or NCRYPT_SILENT_FLAG
            Dim size = 0
            Dim st = If(encrypt, NCryptEncrypt(key, data, data.Length, pInfo, Nothing, 0, size, flags),
                                 NCryptDecrypt(key, data, data.Length, pInfo, Nothing, 0, size, flags))
            If st <> 0 OrElse size <= 0 Then Return Nothing
            Dim out(size - 1) As Byte
            st = If(encrypt, NCryptEncrypt(key, data, data.Length, pInfo, out, out.Length, size, flags),
                             NCryptDecrypt(key, data, data.Length, pInfo, out, out.Length, size, flags))
            If st <> 0 Then Return Nothing
            If size < out.Length Then Array.Resize(out, size)
            Return out
        Finally
            If pInfo <> IntPtr.Zero Then Marshal.FreeHGlobal(pInfo)
            Marshal.FreeHGlobal(info.pszAlgId)
        End Try
    End Function

    ''' <summary>Removes the TPM key (Uninstall).</summary>
    Friend Sub DeleteKey()
        Try
            Dim prov As IntPtr
            If NCryptOpenStorageProvider(prov, Provider, 0) <> 0 Then Return
            Dim key As IntPtr
            If NCryptOpenKey(prov, key, KeyName, 0, NCRYPT_MACHINE_KEY_FLAG Or NCRYPT_SILENT_FLAG) = 0 Then
                NCryptDeleteKey(key, 0)                             ' also frees the handle
            End If
            NCryptFreeObject(prov)
        Catch
        End Try
    End Sub
End Module

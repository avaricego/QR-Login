' ============================================================================
'  QrEncoder.vb - small QR Code generator (byte mode, versions 1-40)
'  Based on the public algorithm described by Project Nayuki (MIT license).
' ============================================================================
Imports System.Drawing

Public Enum QrEcc
    Low = 0
    Medium = 1
    Quartile = 2
    High = 3
End Enum

Public NotInheritable Class QrEncoder

    Private Shared ReadOnly EccCodewordsPerBlock As Integer()() = {
        New Integer() {-1, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28, 28, 28, 30, 30, 26, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
        New Integer() {-1, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26, 26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28},
        New Integer() {-1, 13, 22, 18, 26, 18, 24, 18, 22, 20, 24, 28, 26, 24, 20, 30, 24, 28, 28, 26, 30, 28, 30, 30, 30, 30, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
        New Integer() {-1, 17, 28, 22, 16, 22, 28, 26, 26, 24, 28, 24, 28, 22, 24, 24, 30, 28, 28, 26, 28, 30, 24, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30}}

    Private Shared ReadOnly NumErrorCorrectionBlocks As Integer()() = {
        New Integer() {-1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8, 8, 9, 9, 10, 12, 12, 12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25},
        New Integer() {-1, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16, 17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49},
        New Integer() {-1, 1, 1, 2, 2, 4, 4, 6, 6, 8, 8, 8, 10, 12, 16, 12, 17, 16, 18, 21, 20, 23, 23, 25, 27, 29, 34, 34, 35, 38, 40, 43, 45, 48, 51, 53, 56, 59, 62, 65, 68},
        New Integer() {-1, 1, 1, 2, 4, 4, 4, 5, 6, 8, 8, 11, 11, 16, 16, 18, 16, 19, 21, 25, 25, 25, 34, 30, 32, 35, 37, 40, 42, 45, 48, 51, 54, 57, 60, 63, 66, 70, 74, 77, 81}}

    Private ReadOnly version As Integer
    Private ReadOnly size As Integer
    Private ReadOnly ecl As QrEcc
    Private ReadOnly modules As Boolean(,)
    Private ReadOnly isFunction As Boolean(,)

    ''' <summary>Encodes text (UTF-8, byte mode) and returns the dark/light module grid [y, x].</summary>
    Public Shared Function Encode(text As String, Optional eccLevel As QrEcc = QrEcc.Medium) As Boolean(,)
        Dim data = Encoding.UTF8.GetBytes(text)
        Dim ver As Integer = 0
        For v = 1 To 40
            Dim countBits = If(v <= 9, 8, 16)
            Dim usedBits = 4 + countBits + data.Length * 8
            If usedBits <= GetNumDataCodewords(v, eccLevel) * 8 Then ver = v : Exit For
        Next
        If ver = 0 Then Throw New ArgumentException("Text too long for a QR code")

        ' --- build the bit stream ---
        Dim bits As New List(Of Boolean)
        AppendBits(bits, 4, 4)                                   ' byte mode indicator 0100
        AppendBits(bits, data.Length, If(ver <= 9, 8, 16))
        For Each b In data
            AppendBits(bits, b, 8)
        Next
        Dim capacity = GetNumDataCodewords(ver, eccLevel) * 8
        AppendBits(bits, 0, Math.Min(4, capacity - bits.Count))   ' terminator
        AppendBits(bits, 0, (8 - bits.Count Mod 8) Mod 8)
        Dim pad = 236
        While bits.Count < capacity
            AppendBits(bits, pad, 8)
            pad = If(pad = 236, 17, 236)
        End While
        Dim codewords(bits.Count \ 8 - 1) As Byte
        For i = 0 To bits.Count - 1
            If bits(i) Then codewords(i >> 3) = CByte(codewords(i >> 3) Or (1 << (7 - (i And 7))))
        Next

        Dim qr As New QrEncoder(ver, eccLevel, codewords)
        Return qr.modules
    End Function

    ''' <summary>Makes a black-on-white bitmap of the QR code.</summary>
    Public Shared Function ToBitmap(grid As Boolean(,), scale As Integer, border As Integer) As Bitmap
        Dim n = grid.GetLength(0)
        Dim px = (n + border * 2) * scale
        Dim bmp As New Bitmap(px, px)
        Using g = Graphics.FromImage(bmp)
            g.Clear(Color.White)
            For y = 0 To n - 1
                For x = 0 To n - 1
                    If grid(y, x) Then g.FillRectangle(Brushes.Black, (x + border) * scale, (y + border) * scale, scale, scale)
                Next
            Next
        End Using
        Return bmp
    End Function

    Private Shared Sub AppendBits(list As List(Of Boolean), value As Integer, count As Integer)
        For i = count - 1 To 0 Step -1
            list.Add(((value >> i) And 1) <> 0)
        Next
    End Sub

    ' ------------------------------------------------------------------
    Private Sub New(ver As Integer, level As QrEcc, dataCodewords As Byte())
        version = ver
        ecl = level
        size = ver * 4 + 17
        ReDim modules(size - 1, size - 1)
        ReDim isFunction(size - 1, size - 1)

        DrawFunctionPatterns()
        Dim allCodewords = AddEccAndInterleave(dataCodewords)
        DrawCodewords(allCodewords)

        ' choose the mask with the lowest penalty
        Dim bestMask = 0, bestPenalty = Integer.MaxValue
        For m = 0 To 7
            ApplyMask(m)
            DrawFormatBits(m)
            Dim p = GetPenaltyScore()
            If p < bestPenalty Then bestPenalty = p : bestMask = m
            ApplyMask(m)                                           ' undo (XOR)
        Next
        ApplyMask(bestMask)
        DrawFormatBits(bestMask)
    End Sub

    Private Sub SetFunctionModule(x As Integer, y As Integer, dark As Boolean)
        modules(y, x) = dark
        isFunction(y, x) = True
    End Sub

    Private Sub DrawFunctionPatterns()
        For i = 0 To size - 1
            SetFunctionModule(6, i, i Mod 2 = 0)
            SetFunctionModule(i, 6, i Mod 2 = 0)
        Next
        DrawFinderPattern(3, 3)
        DrawFinderPattern(size - 4, 3)
        DrawFinderPattern(3, size - 4)

        Dim pos = GetAlignmentPatternPositions()
        Dim n = pos.Length
        For i = 0 To n - 1
            For j = 0 To n - 1
                If Not ((i = 0 AndAlso j = 0) OrElse (i = 0 AndAlso j = n - 1) OrElse (i = n - 1 AndAlso j = 0)) Then
                    DrawAlignmentPattern(pos(i), pos(j))
                End If
            Next
        Next
        DrawFormatBits(0)
        DrawVersion()
    End Sub

    Private Sub DrawFinderPattern(x As Integer, y As Integer)
        For dy = -4 To 4
            For dx = -4 To 4
                Dim dist = Math.Max(Math.Abs(dx), Math.Abs(dy))
                Dim xx = x + dx, yy = y + dy
                If xx >= 0 AndAlso xx < size AndAlso yy >= 0 AndAlso yy < size Then
                    SetFunctionModule(xx, yy, dist <> 2 AndAlso dist <> 4)
                End If
            Next
        Next
    End Sub

    Private Sub DrawAlignmentPattern(x As Integer, y As Integer)
        For dy = -2 To 2
            For dx = -2 To 2
                SetFunctionModule(x + dx, y + dy, Math.Max(Math.Abs(dx), Math.Abs(dy)) <> 1)
            Next
        Next
    End Sub

    Private Function GetAlignmentPatternPositions() As Integer()
        If version = 1 Then Return New Integer() {}
        Dim numAlign = version \ 7 + 2
        Dim stepSize = ((version * 8 + numAlign * 3 + 5) \ (numAlign * 4 - 4)) * 2
        Dim result As New List(Of Integer) From {6}
        Dim p = size - 7
        While result.Count < numAlign
            result.Insert(1, p)
            p -= stepSize
        End While
        Return result.ToArray()
    End Function

    Private Sub DrawFormatBits(mask As Integer)
        Dim formatBits = {1, 0, 3, 2}(CInt(ecl))
        Dim data = (formatBits << 3) Or mask
        Dim remainder = data
        For i = 0 To 9
            remainder = (remainder << 1) Xor ((remainder >> 9) * &H537)
        Next
        Dim bits = ((data << 10) Or remainder) Xor &H5412

        For i = 0 To 5
            SetFunctionModule(8, i, GetBit(bits, i))
        Next
        SetFunctionModule(8, 7, GetBit(bits, 6))
        SetFunctionModule(8, 8, GetBit(bits, 7))
        SetFunctionModule(7, 8, GetBit(bits, 8))
        For i = 9 To 14
            SetFunctionModule(14 - i, 8, GetBit(bits, i))
        Next
        For i = 0 To 7
            SetFunctionModule(size - 1 - i, 8, GetBit(bits, i))
        Next
        For i = 8 To 14
            SetFunctionModule(8, size - 15 + i, GetBit(bits, i))
        Next
        SetFunctionModule(8, size - 8, True)                       ' always-dark module
    End Sub

    Private Sub DrawVersion()
        If version < 7 Then Return
        Dim remainder = version
        For i = 0 To 11
            remainder = (remainder << 1) Xor ((remainder >> 11) * &H1F25)
        Next
        Dim bits = (version << 12) Or remainder
        For i = 0 To 17
            Dim bit = GetBit(bits, i)
            Dim a = size - 11 + i Mod 3
            Dim b = i \ 3
            SetFunctionModule(a, b, bit)
            SetFunctionModule(b, a, bit)
        Next
    End Sub

    Private Function AddEccAndInterleave(data As Byte()) As Byte()
        Dim numBlocks = NumErrorCorrectionBlocks(CInt(ecl))(version)
        Dim blockEccLen = EccCodewordsPerBlock(CInt(ecl))(version)
        Dim rawCodewords = GetNumRawDataModules(version) \ 8
        Dim numShortBlocks = numBlocks - rawCodewords Mod numBlocks
        Dim shortBlockLen = rawCodewords \ numBlocks

        Dim blocks As New List(Of Byte())
        Dim divisor = ReedSolomonComputeDivisor(blockEccLen)
        Dim k = 0
        For i = 0 To numBlocks - 1
            Dim datLen = shortBlockLen - blockEccLen + If(i < numShortBlocks, 0, 1)
            Dim dat(datLen - 1) As Byte
            Array.Copy(data, k, dat, 0, datLen)
            k += datLen
            Dim ecc = ReedSolomonComputeRemainder(dat, divisor)
            Dim block As New List(Of Byte)(dat)
            If i < numShortBlocks Then block.Add(0)
            block.AddRange(ecc)
            blocks.Add(block.ToArray())
        Next

        Dim result As New List(Of Byte)
        For i = 0 To blocks(0).Length - 1
            For j = 0 To blocks.Count - 1
                If i <> shortBlockLen - blockEccLen OrElse j >= numShortBlocks Then result.Add(blocks(j)(i))
            Next
        Next
        Return result.ToArray()
    End Function

    Private Sub DrawCodewords(data As Byte())
        Dim i = 0
        Dim right = size - 1
        While right >= 1
            If right = 6 Then right = 5
            For vert = 0 To size - 1
                For j = 0 To 1
                    Dim x = right - j
                    Dim upward = ((right + 1) And 2) = 0
                    Dim y = If(upward, size - 1 - vert, vert)
                    If Not isFunction(y, x) AndAlso i < data.Length * 8 Then
                        modules(y, x) = GetBit(data(i >> 3), 7 - (i And 7))
                        i += 1
                    End If
                Next
            Next
            right -= 2
        End While
    End Sub

    Private Sub ApplyMask(mask As Integer)
        For y = 0 To size - 1
            For x = 0 To size - 1
                Dim invert As Boolean
                Select Case mask
                    Case 0 : invert = (x + y) Mod 2 = 0
                    Case 1 : invert = y Mod 2 = 0
                    Case 2 : invert = x Mod 3 = 0
                    Case 3 : invert = (x + y) Mod 3 = 0
                    Case 4 : invert = (x \ 3 + y \ 2) Mod 2 = 0
                    Case 5 : invert = x * y Mod 2 + x * y Mod 3 = 0
                    Case 6 : invert = (x * y Mod 2 + x * y Mod 3) Mod 2 = 0
                    Case Else : invert = ((x + y) Mod 2 + x * y Mod 3) Mod 2 = 0
                End Select
                If invert AndAlso Not isFunction(y, x) Then modules(y, x) = Not modules(y, x)
            Next
        Next
    End Sub

    ' Simplified penalty (rules 1, 2, 3, 4 of the QR standard) - only used to pick a nice mask.
    Private Function GetPenaltyScore() As Integer
        Dim result = 0
        For pass = 0 To 1
            For a = 0 To size - 1
                Dim runColor = False, runLen = 0
                For b = 0 To size - 1
                    Dim c = If(pass = 0, modules(a, b), modules(b, a))
                    If b = 0 OrElse c <> runColor Then
                        runColor = c : runLen = 1
                    Else
                        runLen += 1
                        If runLen = 5 Then result += 3 Else If runLen > 5 Then result += 1
                    End If
                Next
                Dim line = a, horizontal = (pass = 0)
                Dim m = Function(t As Integer) If(horizontal, modules(line, t), modules(t, line))
                For b = 0 To size - 7                                ' finder-like 1:1:3:1:1
                    If m(b) AndAlso Not m(b + 1) AndAlso m(b + 2) AndAlso m(b + 3) AndAlso m(b + 4) AndAlso Not m(b + 5) AndAlso m(b + 6) Then
                        Dim lightBefore = b >= 4 AndAlso Not m(b - 1) AndAlso Not m(b - 2) AndAlso Not m(b - 3) AndAlso Not m(b - 4)
                        Dim lightAfter = b + 10 < size AndAlso Not m(b + 7) AndAlso Not m(b + 8) AndAlso Not m(b + 9) AndAlso Not m(b + 10)
                        If lightBefore OrElse lightAfter Then result += 40
                    End If
                Next
            Next
        Next
        For y = 0 To size - 2
            For x = 0 To size - 2
                Dim c = modules(y, x)
                If c = modules(y, x + 1) AndAlso c = modules(y + 1, x) AndAlso c = modules(y + 1, x + 1) Then result += 3
            Next
        Next
        Dim dark = 0
        For y = 0 To size - 1
            For x = 0 To size - 1
                If modules(y, x) Then dark += 1
            Next
        Next
        Dim total = size * size
        Dim k = (Math.Abs(dark * 20 - total * 10) + total - 1) \ total - 1
        result += Math.Max(0, k) * 10
        Return result
    End Function

    Private Shared Function GetNumRawDataModules(ver As Integer) As Integer
        Dim result = (16 * ver + 128) * ver + 64
        If ver >= 2 Then
            Dim numAlign = ver \ 7 + 2
            result -= (25 * numAlign - 10) * numAlign - 55
            If ver >= 7 Then result -= 36
        End If
        Return result
    End Function

    Private Shared Function GetNumDataCodewords(ver As Integer, level As QrEcc) As Integer
        Return GetNumRawDataModules(ver) \ 8 - EccCodewordsPerBlock(CInt(level))(ver) * NumErrorCorrectionBlocks(CInt(level))(ver)
    End Function

    Private Shared Function ReedSolomonComputeDivisor(degree As Integer) As Byte()
        Dim result(degree - 1) As Byte
        result(degree - 1) = 1
        Dim root = 1
        For i = 0 To degree - 1
            For j = 0 To degree - 1
                result(j) = CByte(ReedSolomonMultiply(result(j), root))
                If j + 1 < degree Then result(j) = CByte(result(j) Xor result(j + 1))
            Next
            root = ReedSolomonMultiply(root, 2)
        Next
        Return result
    End Function

    Private Shared Function ReedSolomonComputeRemainder(data As Byte(), divisor As Byte()) As Byte()
        Dim result(divisor.Length - 1) As Byte
        For Each b In data
            Dim factor = b Xor result(0)
            Array.Copy(result, 1, result, 0, result.Length - 1)
            result(result.Length - 1) = 0
            For i = 0 To result.Length - 1
                result(i) = CByte(result(i) Xor ReedSolomonMultiply(divisor(i), factor))
            Next
        Next
        Return result
    End Function

    Private Shared Function ReedSolomonMultiply(x As Integer, y As Integer) As Integer
        Dim z = 0
        For i = 7 To 0 Step -1
            z = (z << 1) Xor ((z >> 7) * &H11D)
            z = z Xor (((y >> i) And 1) * x)
        Next
        Return z And &HFF
    End Function

    Private Shared Function GetBit(x As Integer, i As Integer) As Boolean
        Return ((x >> i) And 1) <> 0
    End Function
End Class

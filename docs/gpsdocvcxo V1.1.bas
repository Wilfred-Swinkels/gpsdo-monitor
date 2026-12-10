'**************************************************************************
'*  GPS disciplined oven controlled voltage controlled crystal oscillator  *
'**************************************************************************

$regfile = "m328pdef.dat"
$crystal = 16000000
$hwstack = 35
$swstack = 10
$framesize = 32
$bigstrings
$baud = 57600
'Config Single = Scientific , Digits = 2

Config Clock = User                                         'Use USER to write/use your own code
Config Date = Dmy , Separator = "-"

Config Lcdpin = Pin , Db4 = Portd.4 , Db5 = Portd.5 , Db6 = Portd.6 , Db7 = Portd.7 , E = Portb.1 , Rs = Portb.0
Config Lcd = 20 * 4                                         'configure lcd screen
Cursor Off

Config Adc = Single , Prescaler = Auto
Start Adc

Config Portc.2 = Input : Rubstat Alias Pinc.2               'BITE signal comes in here (lock=0  unlock=1)
Config Portb.5 = Input : Set Pinb.5 : Switch1 Alias Pinb.5  'pushbutton 'enable pullup 'rename



'************************  config and read 2 comports ********************************
Open "comd.3:4800,8,n,1" For Input As #1                    ' INT1 fll RXD
Open "comc.5:4800,8,n,1" For Output As #4                   ' fll TXD
Open "comd.2:9600,8,n,1" For Input As #2                    ' INT0 GPS RXD
Open "comc.4:9600,8,n,1" For Output As #3                   ' GPS TXD

On Int0 Gpsstat_isr
Config Int0 = Falling

On Int1 Fllstat_isr
Config Int1 = Falling

'On Urxc Rxcom_isr
'Enable Urxc


'****************************************************************************
'declarations
Declare Sub Meetulamp
Declare Sub Meetuxtal
Declare Sub Calibrate_adc_lamp_voltage
Declare Sub Calibrate_adc_xtal_voltage
Declare Sub Timestuff
Declare Sub Dstcheck
Declare Sub Calcdev
Declare Sub Fllstatusregel
Declare Sub Gpsstatusregel

Dim Dst As Bit
Dim X As Integer

'GPS variabelen
Dim Gpschar As Byte
Dim Zdastat$ As String * 40
Dim Ggastat$ As String * 90
Dim Gsvstat$ As String * 90
Dim Gpsstat$ As String * 254
Dim Gpsstatbuf$ As String * 254
Dim Nmea(20) As String * 10
Dim Nmea2(20)as String * 13
Dim Snr$(20) As String * 7                                  ' snr 2 numbers = 2 bytes
Dim Snr(20) As Integer                                      ' snr number buffer to add
Dim Snrbuf As Integer

Dim Nmeacnt As Byte
Dim Uur As String * 2
Dim Minuut As String * 2
Dim Seconde As String * 2
Dim Tijd As String * 8
Dim Datum As String * 10
Dim Dd As String * 2
Dim Mm As String * 2
Dim Yy As String * 4

'calculate time stuff
Dim Bweekday As Byte , Strweekday As String * 10
Dim Strdate As String * 8
Dim Strtime As String * 8
Dim Lsyssec As Long
Const Utcoffset = 3600                                      'utc+1 in seconds
Dim Currenttime As Long

Dim Fullyear As Integer
Dim Times As Integer
Dim Division As Integer
Dim Calcbuf As Integer
Dim Dststartday As Byte
Dim Dststopday As Byte
Dim Dststartdate As Long
Dim Dststopdate As Long

'fll variabelen
Dim Fllchar As Byte
Dim Fllstat$ As String * 40
Dim Fllstatbuf$ As String * 40
Dim Fllstat As String * 1
Dim Fllcnt As Byte
Dim Fll(10) As String * 5
Dim Todec As Integer

' adc variablelen
Dim Gainlamp As Single
Dim Offsetlamp As Single
Dim Offsettussen As Single
Dim Gainxtal As Single
Dim Offsetxtal As Single
Dim Adcdiff As Single
Dim Adchighl As Integer
Dim Adchighx As Integer
Dim Adclowl As Integer
Dim Adclowx As Integer
Dim Adcval As Integer
Dim Uconvert As Single

' rubidium variabelen
Dim Ulamp As Single
Dim Uxtal As Single
Dim Ulamp$ As String * 20
Dim Uxtal$ As String * 20
Dim Rubstat$ As String * 3
Dim Lockbit As Bit

' freq deviatie variabelen
' delta= sqrt(sigma((xi-xavg)^2/nx)

Dim Rx As Bit
Dim Set1sttimestamp As Bit
Dim Timestamp As Word
Dim 1sttimestamp As Double
Dim Sum As Double
Dim Nx As Double                                            'Single
Dim Xi As Double
Dim Subtract As Double
Dim Square As Double
Dim Xavg As Double
Dim Delta As Double
Dim Root As Double
Dim Root$ As String * 22
Dim Todecimal As Double
Dim Dotimestamp As Double


Dim Lengte As Byte
Dim Puntpos As Byte
Dim Telnullen As Byte
Dim Nullen As String * 2
Dim Punt$ As String * 20
Dim Exponent As Byte
Dim Rest$ As String * 5

Dim Flldisableonce As Bit
Dim Fllenableonce As Bit
Dim Flllocked As Bit
Dim Gpslck$ As String * 1
'*******************************  config EEPROM    **********************************
Dim Eepromgainlamp As Eram Single
Dim Eepromoffsetlamp As Eram Single
Dim Eepromgainxtal As Eram Single
Dim Eepromoffsetxtal As Eram Single

'*******************************  Lees EEPROM    **********************************
Gainlamp = Eepromgainlamp
Offsetlamp = Eepromoffsetlamp
Gainxtal = Eepromgainxtal
Offsetxtal = Eepromoffsetxtal

Deflcdchar 0 , 4 , 14 , 21 , 4 , 4 , 4 , 32 , 32            'up arrow       deze moeten! voor de eerste Cls staan
Deflcdchar 1 , 32 , 32 , 4 , 4 , 4 , 21 , 14 , 4            'down arrow     replace [x] with number (0-7)  aanroepen met chr(#)  0 en 1 in dit geval

Cls
Locate 1 , 1 : Lcd "      Wilfred's "
Locate 2 , 1 : Lcd "   GPS disciplined"
Locate 3 , 1 : Lcd " Rubidium Oscillator"
Locate 4 , 1 : Lcd ""
Wait 2
Cls
'Goto Over
Locate 1 , 1 : Lcd Gainlamp
Locate 2 , 1 : Lcd Offsetlamp
Locate 3 , 1 : Lcd Gainxtal
Locate 4 , 1 : Lcd Offsetxtal
Wait 2

Over:
'calibrate ADC's

If Switch1 = 0 Then
   Cls
   Bitwait Switch1 , Set
   Locate 1 , 1 : Lcd "   ADC Calibration  "
   Locate 2 , 1 : Lcd "Connect 0.25V to"
   Locate 3 , 1 : Lcd "both inputs"
   Locate 4 , 1 : Lcd "press button"
   Bitwait Switch1 , Reset
   Adclowl = Getadc(0)
   Adclowx = Getadc(1)
   Wait 1
   Bitwait Switch1 , Set
   Cls
   Locate 1 , 1 : Lcd "Ulampl: " ; Adclowl
   Locate 2 , 1 : Lcd "Uxtall: " ; Adclowx
   Locate 4 , 1 : Lcd "press button"
   Bitwait Switch1 , Reset
   Waitms 150
   Bitwait Switch1 , Set
   Wait 1
   Cls
   Locate 2 , 1 : Lcd "Connect 14.00V to"
   Locate 3 , 1 : Lcd "both inputs"
   Locate 4 , 1 : Lcd "press button"
   Bitwait Switch1 , Reset
   Adchighl = Getadc(0)
   Adchighx = Getadc(1)
   Wait 1
   Bitwait Switch1 , Set
   Cls
   Locate 1 , 1 : Lcd "Ulamph: " ; Adchighl
   Locate 2 , 1 : Lcd "Uxtalh: " ; Adchighx
   Locate 4 , 1 : Lcd "press button"
   Bitwait Switch1 , Reset
   Cls
   Calibrate_adc_lamp_voltage
   Calibrate_adc_xtal_voltage

   Do
      Meetulamp
      Meetuxtal
      Locate 1 , 1 : Lcd "     Result"
      Locate 2 , 1 : Lcd "Ulamp: " ; Ulamp$
      Locate 3 , 1 : Lcd "Uxtal: " ; Uxtal$
      Locate 4 , 1 : Lcd "press button"
   Loop Until Switch1 = 0
   Wait 1
End If
Bitwait Switch1 , Set
Cls

Flldisableonce = 0
Set1sttimestamp = 0

Enable Int1
Enable Int0
Enable Interrupts
'**********************************   main loop   ******************************
Do

   Locate 1 , 1 : Lcd "FLL: "
   Locate 2 , 1 : Lcd "Rub: "

   If Rubstat = 0 Then Rubstat$ = "L " Else Rubstat$ = "U "
   Locate 2 , 6 : Lcd Rubstat$
   Meetulamp
   Meetuxtal

   If Rubstat = 1 Then                                      ' Rb is unlocked
      If Flldisableonce = 0 Then
         Print #4 , "D"                                     ' disable fll
         Waitms 50
         Print #4 , "T016B"                                 ' zet DAC @ dec. 363 = locked value
         Waitms 50
         Set Flldisableonce
      End If
   End If

   If Rubstat = 0 Then
      If Fllenableonce = 0 Then                             ' Rb is locked
         Do
            Print #4 , "S0002"                              ' kleine samples totdat fll is locked
         Loop Until Left(fllstat$ , 5) = "S0002"
         Print #4 , "E"                                     ' enable de fll
         Set Fllenableonce                                  ' stuur het maar 1 keer
      End If
   End If

   If Fll(1) = "L" Then
      If Flllocked = 0 Then
         Print #4 , "A"                                     ' clears any latched alarms
         Waitms 50
         Do
            Print #4 , "S02BC"                              ' if fll locked dan grote samples (700 dec)
         Loop Until Left(fllstat$ , 5) = "S02BC"
         Set Flllocked
      End If
   End If

   Fllcnt = Split(fllstat$ , Fll(1) , "|")

   Todec = Hexval(fll(8))                                   ' freq verschil
   Fll(8) = Str(todec)

   Fllstatusregel                                           'regel 1 op het display
   'Calcdev                                                  'calculate the deviation

   Timestuff
   Gpsstatusregel

    If Instr(gpsstat$ , "GGA") > 0 Then                     'number of sat's
      Ggastat$ = Gpsstat$
   Elseif Instr(gpsstat$ , "GSV") > 0 Then                  ' signal strenght
      Gsvstat$ = Gpsstat$
   Elseif Instr(gpsstat$ , "ZDA") > 0 Then                  ' time
      Zdastat$ = Gpsstat$
   End If

Loop

'**************************************************************************************
'**************************************************************************************
'**************************************************************************************


Sub Fllstatusregel

   If Fll(4) = "+" Then
      Locate 1 , 8 : Lcd Chr(0) ; " "                       'pijltje naar boven (lcddefchar)
   Elseif Fll(4) = "=" Then
      Locate 1 , 8 : Lcd "= "
   Elseif Fll(4) = "-" Then
      Locate 1 , 8 : Lcd Chr(1) ; " "                       'pijltje naar beneden
   Elseif Fll(4) = "." Then
      Locate 1 , 8 : Lcd "   "
   End If

   Locate 1 , 6 : Lcd Fll(1) ; " "                          'fllstat
   Locate 1 , 11 : Lcd Format(fll(8) , "+00") ; " "         'Freqdiff
   Locate 1 , 15 : Lcd Fll(6) ; "  "                        'Freq
End Sub

Sub Gpsstatusregel
   '-----   number of sats used    -----
   Nmeacnt = Split(ggastat$ , Nmea2(1) , ",")
   Nmea2(8) = Left(nmea2(8) , 2)
   If Val(nmea2(8)) < 4 Then Gpslck$ = "U" Else Gpslck$ = "L"

   '-----   4 sat avg of snr    -----
   Nmeacnt = Split(gsvstat$ , Snr$(1) , ",")
   If Snr$(3) = "1" Then                                    ' average snr levels of 1 page of sats
         Snr$(20) = Left(snr$(20) , 2)
         For X = 8 To 20 Step 4
            If Snr$(x) = "" Then Snr$(x) = "30"             'in case of a empty value in the string
            Snr(x) = Val(snr$(x) )
            Snrbuf = Snrbuf + Snr(x)
         Next X
      Snrbuf = Snrbuf / 4
   End If

   Locate 3 , 01 : Lcd "GPS: " ; Gpslck$ ; " SV" ; Format(nmea2(8) , "00") ; "   SNR" ; Snrbuf ; " "

End Sub


Sub Timestuff
   ' -----    time  stuff    -----
   Nmeacnt = Split(zdastat$ , Nmea(1) , ",")
   Nmea(2) = Left(nmea(2) , 6)
   Uur = Left(nmea(2) , 2)
   Minuut = Mid(nmea(2) , 3 , 2)
   Seconde = Right(nmea(2) , 2)
   Dd = Nmea(3)
   Mm = Nmea(4)
   Yy = Right(nmea(5) , 2)
   Tijd = Uur + ":" + Minuut + ":" + Seconde
   Datum = Dd + "-" + Mm + "-" + Yy
   Lsyssec = Syssec(tijd , Datum )
   Currenttime = Lsyssec + Utcoffset                        'I live in gmt+1
   Dstcheck
   If Dst = 1 Then Currenttime = Currenttime + 3600
   Bweekday = Dayofweek(currenttime)
   Strweekday = Lookupstr(bweekday , Weekdays)
   Strtime = Time(currenttime)
   Strdate = Date(currenttime)

   Locate 4 , 1 : Lcd Strtime ; " " ; Strweekday ; " " ; Strdate

End Sub

   'read this http://www.webexhibits.org/daylightsaving/i.html
   'European Economic Community:
   'Begin Dst : Sunday March(31 -(5 * Y / 4 + 4) Mod 7) At 1h U.t.
   'End Dst : Sunday October(31 -(5 * Y / 4 + 1) Mod 7) At 1h U.t.
   'Since 1996 , Valid Through 2099
   'and read this http://delphiforfun.org/programs/math_topics/dstcalc.htm

Sub Dstcheck
   Fullyear = Val(yy) + 2000                                'we need a 4 digit year like 2015  yy is the year string coming from my GPS
                                        ' had lots of trouble with  _year=val(right(yy,2))   hence this "work around"
   ' find startdate  dst
   Times = 5 * Fullyear
   Division = Times / 4
   Calcbuf = Division + 4
   Calcbuf = Calcbuf Mod 7
   Dststartday = 31 - Calcbuf

   ' find stop date dst
   Calcbuf = Division + 1
   Calcbuf = Calcbuf Mod 7
   Dststopday = 31 - Calcbuf

   'plug in the rest to make a DST date
   _sec = 0 : _min = 0 : _hour = 2 : _day = Dststartday : _month = 3 : _year = Val(yy)
   Dststartdate = Syssec()

   _sec = 0 : _min = 0 : _hour = 2 : _day = Dststopday : _month = 10 : _year = Val(yy)
   Dststopdate = Syssec()

   If Currenttime >= Dststartdate And Currenttime <= Dststopdate Then Set Dst Else Reset Dst
End Sub

Sub Meetulamp
   Adcval = Getadc(0)
   Uconvert = Adcval + Offsetlamp
   Ulamp = Gainlamp * Uconvert
   Ulamp$ = Fusing(ulamp , "#.##")
   Locate 2 , 8 : Lcd "L" ; Ulamp$
End Sub

Sub Meetuxtal
   Adcval = Getadc(1)
   Uconvert = Adcval + Offsetxtal
   Uxtal = Gainxtal * Uconvert
   Uxtal$ = Fusing(uxtal , "#.##")
   Locate 2 , 15 : Lcd "X" ; Uxtal$ ; " "
End Sub

'************************   calibratie van de ADC   **********************
'Gain = (Uhi - Ulo) / (ADChi - ADClo)  volt/increment
'Offset= (Ulo / Gain) - ADClo
'P = Gain * (Uadc + offset)
'de adc waarde wordt gesaved in eeprom
'zet Ucal op 14,00V = Uhi
'zet Ucal op 0,25V = Ulo

Sub Calibrate_adc_lamp_voltage
   Adcdiff = Adchighl - Adclowl
   Gainlamp = 13.75 / Adcdiff                               '14.00-0.25=13.75  Uhi- Ulo
   Offsettussen = 0.25 / Gainlamp
   Offsetlamp = Offsettussen - Adclowl
   Eepromgainlamp = Gainlamp
   Eepromoffsetlamp = Offsetlamp
End Sub

Sub Calibrate_adc_xtal_voltage
   Adcdiff = Adchighx - Adclowx
   Gainxtal = 13.75 / Adcdiff                               '14.00-0.25=13.75  Uhi- Ulo
   Offsettussen = 0.25 / Gainxtal
   Offsetxtal = Offsettussen - Adclowx
   Eepromgainxtal = Gainxtal
   Eepromoffsetxtal = Offsetxtal
End Sub


Sub Calcdev                                                 'calculate the frequency deviation
'delta= sqrt(sigma((xi-xavg)^2/nx)
   If Rx = 1 Then
      If Todec > 10 Then Exit Sub
      If Todec < -10 Then Exit Sub
    Disable Interrupts
      Incr Nx
      Todecimal = Todec
      Xi = Todecimal * 0.00000000625
      Sum = Sum + Xi
      Xavg = Sum / Nx
      Subtract = Xi - Xavg
      Square = Subtract ^ 2
      Delta = Square / Nx
      Root = Sqr(delta)
      Root$ = Str(root , 2) + " "
      Puntpos = Instr(root$ , ".")
      Select Case Puntpos
         Case 4
               Punt$ = Left(root$ , 1) + "."
               Rest$ = Mid(root$ , 2 , 2)
               Root$ = Punt$ + Rest$ + "E-10"
         Case 3
               Punt$ = Left(root$ , 1) + "."
               Rest$ = Mid(root$ , 2 , 2)
               Root$ = Punt$ + Rest$ + "E-11"
      End Select
      Print "delta F: " ; Todecimal
      Print "    sum: " ; Sum
      Print "   .pos: " ; Puntpos
      Print "  root$: " ; Root$
    Enable Interrupts
      Locate 1 , 6 : Lcd Nx
      Locate 1 , 13 : Lcd Root$
      Reset Rx
   End If
End Sub

'----    serial isr's    ----
Fllstat_isr:
   Fllchar = Inkey(#1)
   Fllstatbuf$ = Fllstatbuf$ + Chr(fllchar)
   If Fllchar = 10 Then
      Fllstat$ = Fllstatbuf$
      Fllstatbuf$ = ""
      Set Rx
   End If
Return

Gpsstat_isr:
   Gpschar = Inkey(#2)
   Gpsstatbuf$ = Gpsstatbuf$ + Chr(gpschar)
   If Gpschar = 10 Then
      Gpsstat$ = Gpsstatbuf$
      Gpsstatbuf$ = ""
   End If

Return

'Rxcom_isr:

'Return

End

Weekdays:
Data "Mo" , "Tu" , "We" , "Th" , "Fr" , "Sa" , "Su"
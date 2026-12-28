param([switch]$Flash, [string]$Port='COM9',[Parameter(Mandatory)][string]$UsbSerial)
$ErrorActionPreference='Stop'
$device = Get-PnpDevice -PresentOnly -InstanceId "USB\VID_0483&PID_5740\$UsbSerial"
if (!$device.FriendlyName.Contains("($Port)")) {throw 'Unexpected port'}
$s=[System.IO.Ports.SerialPort]::new($Port,115200)
$s.DtrEnable=$true
$s.ReadTimeout=3000
$s.WriteTimeout=3000
$eol="`r`n.`r`n"
$info=if ($Flash) {'F407 FLASH bench synthetic v3.2'} else {'F407 RAM bench synthetic v3.2'}
function Confirm-Reply([string]$expected) {
    $actual=$s.ReadTo($eol)
    if ($actual -cne $expected) {throw "Received [$actual] instead of [$expected]"}
}
try {
    $s.Open()
    Start-Sleep -Milliseconds 100
    $s.Write("in")
    Start-Sleep -Milliseconds 50
    $s.Close()
    Start-Sleep -Milliseconds 200
    $s.Open()
    Start-Sleep -Milliseconds 100
    $s.Write("fo`r`ninfo`n")
    Confirm-Reply 'ERR unknown'
    Confirm-Reply $info
    $s.Write("help`r`ninput 2`ninput 8`ninfo`0`n" + ('x'*49) + "`ninfo`n")
    Confirm-Reply "help`r`ninfo`r`nstatus`r`nstats`r`ninput N"
    Confirm-Reply '1'
    Confirm-Reply 'ERR args'
    Confirm-Reply 'ERR input'
    Confirm-Reply 'ERR long'
    Confirm-Reply $info
    foreach($n in 63,64,65,127,128,129) {
        $s.Write(("`n"*($n-5))+"info`n")
        Confirm-Reply $info
    }
    $s.Write("status`n")
    $first=$s.ReadTo($eol)
    if($first -notmatch '^gen=(\d+) ms=(\d+) inputs=4$'){throw $first}
    $t=[long]$Matches[2]
    $clock=[Diagnostics.Stopwatch]::StartNew()
    $bytes=[Text.Encoding]::ASCII.GetBytes("info`n"*512)
    $writing=$s.BaseStream.WriteAsync($bytes,0,$bytes.Length)
    Start-Sleep -Milliseconds 1200
    for($i=0;$i -lt 512;$i++){Confirm-Reply $info}
    if (!$writing.Wait(3000)){throw "write stalled"}
    $s.Write("status`n")
    $second=$s.ReadTo($eol)
    if($second -notmatch '^gen=(\d+) ms=(\d+) inputs=4$'){throw $second}
    $delta=[long]$Matches[2]-$t
    $hostMs=$clock.ElapsedMilliseconds
    if([Math]::Abs($delta-$hostMs) -gt 100){throw "Clock mismatch $delta / $hostMs"}
    $s.Write("stats`n")
    $s.ReadTo($eol)
    "PASS session, parser, OUT boundaries, 512 replies, MCU $delta ms / host $hostMs ms"
} finally {$s.Dispose()}

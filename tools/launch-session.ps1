<#
.SYNOPSIS
Starts a multiplayer session on this machine: two Clients, alice and bob, joined over UDP to a Dedicated Server or to
alice Hosting, and prints each process's PID, Flecs REST port and log.

.DESCRIPTION
Dedicated: trillek_server on the game port (REST 27761), then alice (REST 27760) and bob (REST 27763), both with
--connect. Hosting: alice with --host (REST 27760, her Integrated Server on 27762), then bob (REST 27763) with
--connect. Each process runs in its own working directory under the build's session-logs/, so each writes its own
log there. Stop the processes by the printed PIDs (Stop-Process -Id ...), never by image name.

.PARAMETER Setup
Dedicated or Hosting.

.PARAMETER Lag
Gives both Clients a worse network: --net-lag 100 --net-jitter 20 --net-loss 5.

.PARAMETER Config
Debug (the default, where Flecs asserts fire) or Release.

.PARAMETER Port
The UDP game port. 27800 unless given.

.EXAMPLE
pwsh tools/launch-session.ps1 -Setup Dedicated -Lag
#>
param(
	[Parameter(Mandatory)][ValidateSet('Dedicated', 'Hosting')][string]$Setup,
	[switch]$Lag,
	[ValidateSet('Debug', 'Release')][string]$Config = 'Debug',
	[int]$Port = 27800
)

$ErrorActionPreference = 'Stop'
$build = Join-Path $PSScriptRoot "../build/desktop-test/apps"
$client = Resolve-Path (Join-Path $build "client/$Config/trillek_client.exe")
$server = Resolve-Path (Join-Path $build "dedicated_server/$Config/trillek_server.exe")
$logs = Join-Path (Split-Path $client) 'session-logs'
$lagFlags = if ($Lag) { @('--net-lag', '100', '--net-jitter', '20', '--net-loss', '5') } else { @() }

# Starts `exe` with `arguments` in a working directory of its own, its REST API on `restPort`, and returns a row for
# the table.
function Start-Game([string]$name, [string]$exe, [string[]]$arguments, [int]$restPort, [string]$integrated = '') {
	$directory = Join-Path $logs $name
	New-Item -ItemType Directory -Force $directory | Out-Null
	$previous = $env:FLECS_REST_PORT
	$env:FLECS_REST_PORT = "$restPort"
	try {
		$process = Start-Process $exe -ArgumentList $arguments -WorkingDirectory $directory -PassThru
	}
	finally {
		$env:FLECS_REST_PORT = $previous
	}
	[pscustomobject]@{
		Name = $name
		PID = $process.Id
		REST = $restPort
		'Integrated REST' = $integrated
		Log = Join-Path $directory ($(if ($exe -eq $server) { 'trillek_server.log' } else { 'trillek_client.log' }))
	}
}

# The Server needs a moment to load and listen before the Clients connect to it.
$rows = @()
if ($Setup -eq 'Dedicated') {
	$rows += Start-Game 'server' $server @('--port', "$Port") 27761
	Start-Sleep -Seconds 2
	$rows += Start-Game 'alice' $client (@('--connect', "localhost:$Port", '--username', 'alice') + $lagFlags) 27760
}
else {
	$rows += Start-Game 'alice' $client (@('--host', "$Port", '--username', 'alice') + $lagFlags) 27760 '27762'
	Start-Sleep -Seconds 3
}
$rows += Start-Game 'bob' $client (@('--connect', "localhost:$Port", '--username', 'bob') + $lagFlags) 27763

$rows | Format-Table -AutoSize
"Game port: UDP $Port. Stop with: Stop-Process -Id $(($rows | ForEach-Object PID) -join ',')"

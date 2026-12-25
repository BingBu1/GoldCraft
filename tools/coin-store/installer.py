# SPDX-License-Identifier: GPL-3.0-or-later
"""Integrate the local ledger installer into the existing managed server updater."""
from pathlib import Path
from hashlib import sha256
import re


PARAMETERS = """[switch]$NoRestart,[switch]$EnableCoins,[ValidateRange(1,65535)][int]$CoinPort=5432,
    [ValidatePattern('^[a-zA-Z0-9_-]{1,63}$')][string]$CoinAdmin='postgres',[switch]$CoinAdminPassfile)"""

# The parent has already checked the engine, payload, launcher, baseline,
# operator settings and rollback journal at this point. No database action
# during -Plan. Run setup before requesting any managed server downtime.
PREFLIGHT = r"""    $coinSetup=Under $package 'CoinSetup.exe'
    if((Hash $coinSetup) -cne '@SETUP_SHA256@'){throw 'Coin setup checksum mismatch. Extract the ZIP again.'}
    $coinDirectory=Under $target '.bingsang-coins'
    $coinInstalled=Test-Path -LiteralPath $coinDirectory -PathType Container
    if($Plan){
        [ordered]@{release=$manifest.release;changed=$rows.Count;baselineVerified=$i;pendingRecovery=($journal -and $journal.status -eq 'prepared');applied=$false;coinsRequested=[bool]$EnableCoins;coinFolderPresent=$coinInstalled}|ConvertTo-Json
        exit 0
    }
    if(!$EnableCoins -and !$coinInstalled -and !$env:GOLDCRAFT_CSO_PERSISTENCE_ROOT -and !$PSBoundParameters.ContainsKey('TargetDirectory')){
        $answer=Read-Host '本机已装 PostgreSQL 18，是否现在创建永久金币和道具库？输入 Y 启用，回车仅更新程序'
        if($answer -match '^(y|yes)$'){$EnableCoins=$true}
    }
    $coinNew=$false
    if($EnableCoins){
        if($env:GOLDCRAFT_CSO_PERSISTENCE_ROOT){throw 'Explicit database configuration detected. Preserve it and run the normal update without -EnableCoins.'}
        if(!$coinInstalled){
            Write-Host "将连接本机 PostgreSQL 端口 $CoinPort，管理员 $CoinAdmin。请使用平时开服的 Windows 账号。"
            if(!$CoinAdminPassfile){Write-Host '如需密码，请在接下来的提示中输入数据库管理员密码。输入时屏幕不显示字符。'}
        }
        if($coinInstalled){Write-Host '旧库首次启用自动补字段时需本机管理员授权，保留原账本和道具。以后普通新增字段由 mp.dll 开服时处理。'}
        $coinArgs=@('--init',$target,[string]$CoinPort,$CoinAdmin)
        if($CoinAdminPassfile){$coinArgs+='--admin-passfile'}
        & $coinSetup @coinArgs
        if($LASTEXITCODE -ne 0){throw 'Coin setup failed before any server stop or file replacement. Keep existing database and private files.'}
        $coinNew=!$coinInstalled
        Write-Host '永久金币和四种道具库已核验。开服后请在服务端控制台输入 csol_coin_status 查看连接状态。'
    }elseif($coinInstalled){
        & $coinSetup --check $target
        if($LASTEXITCODE -eq 2){throw '这是已核验的旧账本。请关闭本窗口，运行同目录 Install-Coins.cmd，选择同一个服根，一次授权升级。保留原数据库和 .bingsang-coins。'}
        if($LASTEXITCODE -ne 0){throw '原账本核验失败。请按上方错误检查 PostgreSQL 服务、端口、登录权限或账本标识。保留原数据库和 .bingsang-coins，游戏文件未替换。'}
        Write-Host 'Existing coin and item configuration verified.'
    }elseif($env:GOLDCRAFT_CSO_PERSISTENCE_ROOT){
        Write-Host 'Existing external database configuration retained. No new database created.'
    }else{
        Write-Warning '本次仅更新游戏。未启用永久金币和四种道具，换图会清空临时金币。要创建金币库请运行 Install-Coins.cmd。'
    }
    if(!$coinNew -and !$rows.Count -and (!$journal -or $journal.status -ne 'prepared')){Write-Host 'Already current. No files copied.';exit 0}"""


def patch(text, digest):
    if not re.fullmatch('[0-9a-f]{64}', digest):
        raise ValueError('Invalid setup digest')
    if text.count('# Automatic server lifecycle v2') != 1 or 'CoinSetup.exe' in text:
        raise ValueError('Unsupported or already modified installer')
    before = """    if($Plan){[ordered]@{release=$manifest.release;changed=$rows.Count;baselineVerified=$i;pendingRecovery=($journal -and $journal.status -eq 'prepared');applied=$false}|ConvertTo-Json;exit 0}
    if(!$rows.Count -and (!$journal -or $journal.status -ne 'prepared')){Write-Host 'Already current. No files copied.';exit 0}"""
    edits = [
        ('[switch]$NoRestart)', PARAMETERS),
        ("    if($Plan -and $Restore)", """    if($Restore -and ($EnableCoins -or $CoinAdminPassfile)){throw 'Restore never creates a coin database'}
    if($CoinAdminPassfile -and !$EnableCoins){throw 'Specify -EnableCoins with -CoinAdminPassfile'}
    if($Plan -and $Restore)"""),
        ("        if(!$journal){throw 'No rollback record exists'}",
         """        if(!$journal){throw 'No rollback record exists'}
        Write-Warning '回滚会保留数据库和私有目录。旧版本可能无法继续写入永久金币。'"""),
        (before, PREFLIGHT.replace('@SETUP_SHA256@', digest)),
    ]
    for original, updated in edits:
        if text.count(original) != 1:
            raise ValueError('Unexpected updater input')
        text = text.replace(original, updated)
    if not (text.index('Check-Publication $package') < text.index('    $coinSetup=')
            < text.index('    if($Plan){') < text.index('        & $coinSetup')
            < text.rindex('$lifecycle=Begin-ServerUpdate')):
        raise ValueError('Unexpected preflight order')
    return text


def enable(folder: Path):
    tool = folder / 'CoinSetup.exe'
    installer = folder / 'Update-Server.ps1'
    entry = folder / 'Update-Server.cmd'
    base = Path(__file__).resolve().parents[2] / 'build'
    if folder != folder.resolve() or not folder.is_relative_to(base):
        raise ValueError('Only a fresh workspace package may be modified')
    for path in (tool, installer, entry):
        if path.resolve() != path or not path.is_file() or path.stat().st_nlink != 1:
            raise ValueError('Expected independent files in a new package')
    checked = patch(installer.read_text('utf-8-sig'), sha256(tool.read_bytes()).hexdigest())
    cmd = entry.read_bytes()
    if cmd.count(b'Update-Server.ps1" %*') != 1:
        raise ValueError('Unsupported Windows entry point')
    cmd = cmd.replace(b'Update-Server.ps1" %*', b'Update-Server.ps1" -EnableCoins %*')
    with (folder / 'Install-Coins.cmd').open('xb') as stream:
        stream.write(cmd)
    temporary = installer.with_suffix('.coin.tmp')
    with temporary.open('x', encoding='utf-8-sig', newline='\r\n') as stream:
        stream.write(checked)
    temporary.replace(installer)

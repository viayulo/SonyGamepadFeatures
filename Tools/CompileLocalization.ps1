# Rebuild the plugin's localization target from the four checked-in PO files.
param(
    [Parameter(Mandatory)] [string] $Project,
    [Parameter(Mandatory)] [string] $EditorCmd
)

$ErrorActionPreference = 'Stop'
$Project = (Resolve-Path -LiteralPath $Project).Path
$EditorCmd = (Resolve-Path -LiteralPath $EditorCmd).Path
$root = (Split-Path -Parent $PSScriptRoot).Replace('\', '/')
$target = 'SonyGamepadFeatures'
$catalog = "$root/Content/Localization/$target"
$languages = 'ja', 'ko', 'zh-Hans', 'zh-Hant'
$cultures = ($languages | ForEach-Object { "CulturesToGenerate=$_" }) -join [Environment]::NewLine

# Start from fresh archives so a removed translation cannot survive a rebuild.
$work = "$root/Intermediate/Localization/$([guid]::NewGuid().ToString('N'))"
New-Item -ItemType Directory -Path $work | Out-Null
@"
[CommonSettings]
SourcePath=$work
DestinationPath=$work
ManifestName=$target.manifest
ArchiveName=$target.archive
PortableObjectName=$target.po
ResourceName=$target.locres
NativeCulture=en
CulturesToGenerate=en
$cultures

[GatherTextStep0]
CommandletClass=GatherTextFromSource
GatheredSourceBasePath=$root/
SearchDirectoryPaths=$root/Source/$target
SearchDirectoryPaths=$root/Source/$($target)Editor
ExcludePathFilters=$root/Source/*/Private/Tests/*
FileNameFilters=*.h
FileNameFilters=*.cpp
ShouldGatherFromEditorOnlyData=true

[GatherTextStep1]
CommandletClass=GatherTextFromMetaData
ModulesToPreload=$target
IncludePathFilters=$root/Source/$target/Public/*
ShouldGatherFromEditorOnlyData=true
InputKeys=DisplayName
OutputNamespaces=UObjectDisplayNames
OutputKeys="{FieldPath}"
InputKeys=ToolTip
OutputNamespaces=UObjectToolTips
OutputKeys="{FieldPath}"

[GatherTextStep2]
CommandletClass=GenerateGatherManifest

[GatherTextStep3]
CommandletClass=GenerateGatherArchive

[GatherTextStep4]
CommandletClass=InternationalizationExport
SourcePath=$catalog
$cultures
bImportLoc=true
bUseCultureDirectory=true

[GatherTextStep5]
CommandletClass=InternationalizationExport
bExportLoc=true
bUseCultureDirectory=true

[GatherTextStep6]
CommandletClass=GenerateTextLocalizationResource
bSkipSourceCheck=false
bValidateFormatPatterns=true
bValidateSafeWhitespace=true
"@ | Set-Content -LiteralPath "$work/Gather.ini" -Encoding UTF8

& $EditorCmd $Project -run=GatherText "-config=$work/Gather.ini" -unattended -nopause -nop4 -nosplash -NullRHI -stdout -FullStdOutLogOutput
if ($LASTEXITCODE -ne 0) { throw "GatherText failed. Check the commandlet log and $work." }

# Only publish complete catalogs. The exported PO files in $work show new or changed strings.
foreach ($language in $languages) {
    $archive = Get-Content -LiteralPath "$work/$language/$target.archive" -Raw | ConvertFrom-Json
    $entries = $archive.Subnamespaces.Children
    $expected = (Select-String -LiteralPath "$catalog/$language/$target.po" -Pattern '^msgctxt ').Count
    if (!$expected -or $entries.Count -ne $expected -or ($entries | Where-Object { !$_.Translation.Text })) {
        throw "Incomplete $language catalog. Compare the checked-in translations with $work/$language/$target.po."
    }
}
foreach ($language in @('en') + $languages) {
    Copy-Item -LiteralPath "$work/$language/$target.locres" -Destination "$catalog/$language/$target.locres" -Force
}
Copy-Item -LiteralPath "$work/$target.locmeta" -Destination $catalog -Force

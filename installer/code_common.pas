{ code_common.pas - part of winperf-mcp.iss: what Setup and the uninstaller both use. }

const
  WM_COPY = $0301;
  NL = #13#10;
  SERVICE_KEY = 'SYSTEM\CurrentControlSet\Services\winperf-mcp';

function UserExe: String;
begin
  Result := ExpandConstant('{localappdata}\Programs\winperf-mcp\winperf-mcp.exe');
end;

function ProgramFilesDir: String;
begin
  if IsWin64 then Result := ExpandConstant('{commonpf64}') else Result := ExpandConstant('{commonpf}');
  Result := Result + '\winperf-mcp';
end;

function ServiceExe: String;
begin
  Result := ProgramFilesDir + '\winperf-mcp.exe';
end;

function DataDir: String;
begin
  Result := ExpandConstant('{localappdata}\winperf-mcp');
end;

function Who: String;
begin
  Result := GetEnv('USERDOMAIN') + '\' + GetUserNameString;
end;

function ServiceInstalled: Boolean;
begin
  Result := RegKeyExists(HKEY_LOCAL_MACHINE, SERVICE_KEY);
end;

{ A switch on the command line, in lower case: /NAME=value. }
function Switch(const Name, Default: String): String;
begin
  Result := Lowercase(ExpandConstant('{param:' + Name + '|' + Default + '}'));
end;

function StartsWith(const S, Prefix: String): Boolean;
begin
  Result := Copy(S, 1, Length(Prefix)) = Prefix;
end;

function Has(const S, Part: String): Boolean;
begin
  Result := Pos(Part, S) > 0;
end;

function YesNo(const B: Boolean): String;
begin
  if B then Result := 'yes' else Result := 'no';
end;

{ Runs the program as the person and gives back what it printed. False when it could not be
  started. }
function RunCapture(const Exe, Params: String; var Lines: TArrayOfString; var Code: Integer): Boolean;
var
  Output: TExecOutput;
begin
  Code := -1;
  SetArrayLength(Lines, 0);
  try
    Result := ExecAndCaptureOutput(Exe, Params, '', SW_HIDE, ewWaitUntilTerminated, Code, Output);
    if Result then Lines := Output.StdOut;
  except
    Result := False;
  end;
  Log('ran: ' + Exe + ' ' + Params + ' -> started ' + YesNo(Result) + ', exit ' + IntToStr(Code));
end;

function Join(const Lines: TArrayOfString; const Indent: String): String;
var
  I: Integer;
begin
  Result := '';
  for I := 0 to GetArrayLength(Lines) - 1 do Result := Result + Indent + Lines[I] + NL;
end;

{ Inno Setup has no clipboard function. A text box copies its own selection when Windows
  sends it WM_COPY, so: select everything, send that, unselect. }
procedure CopyMemo(const M: TNewMemo);
begin
  M.SelectAll;
  SendMessage(M.Handle, WM_COPY, 0, 0);
  M.SelLength := 0;
end;

{ The screens show real paths: it is the person's own PC. Text that is copied is meant for a
  bug report, so there the account's name and the PC's name are masked, as the program masks
  them in its own output. }
function Masked(const S: String): String;
var
  User, Machine: String;
begin
  Result := S;
  User := GetUserNameString;
  Machine := GetComputerNameString;
  if User <> '' then begin
    StringChangeEx(Result, '\Users\' + User + '\', '\Users\*\', True);
    { a very short name could be part of an ordinary word; it is then masked in paths only }
    if Length(User) >= 3 then StringChangeEx(Result, User, '*', True);
  end;
  if Length(Machine) >= 3 then StringChangeEx(Result, Machine, 'PC', True);
end;

{ The program prints a settings file's path with the account's name as *; on a screen the
  person sees their own name. }
function Unmasked(const S: String): String;
begin
  Result := S;
  StringChangeEx(Result, '\Users\*\', '\Users\' + GetUserNameString + '\', True);
end;

{ What a [Copy this text] button does: the masked text goes to the clipboard, and the screen
  keeps showing the real one. }
{ Said beside each Copy button (the design reviewer, 2026-12-11): on the laptop the result was
  selected and copied by hand, which copies what the screen shows, names included. }
function CopyNoteText: String;
begin
  Result := 'Copy leaves out your account and PC names. Text you select and copy yourself does not.';
end;

procedure CopyMasked(const M: TNewMemo);
var
  Shown: String;
begin
  Shown := M.Text;
  M.Text := Masked(Shown);
  CopyMemo(M);
  M.Text := Shown;
end;

var
  LastSavedResult: String; { the newest text SaveResult was given: Setup's exit code is chosen from its first line }

{ The result text goes to the log, and to the file named by /RESULT= when there is one (a
  silent run shows no screen, so this is how a test or a script reads the outcome). }
procedure SaveResult(const Text: String);
var
  Path: String;
begin
  LastSavedResult := Text;
  Path := ExpandConstant('{param:RESULT|}');
  Log('--- result ---' + NL + Text);
  if Path <> '' then SaveStringToFile(Path, Text, False);
end;

{ The file --uninstall-service leaves until the next restart (DESIGN.md D24), if there is one. }
function RenamedLeftover: String;
var
  F: TFindRec;
begin
  Result := '';
  if FindFirst(ProgramFilesDir + '\winperf-mcp.exe.removed-*', F) then begin
    Result := ProgramFilesDir + '\' + F.Name;
    FindClose(F);
  end;
end;

function LeftoverText: String;
begin
  Result := 'ONE FILE REMAINS UNTIL WINDOWS NEXT RESTARTS' + NL + RenamedLeftover + NL +
    'It is the program that removed the service; a running program cannot delete its own file. Windows has been asked to delete it and its folder at the next restart. Until then nothing starts it, and only administrators can change it. Until you restart, Windows may tell other installers that a restart is pending.' + NL;
end;

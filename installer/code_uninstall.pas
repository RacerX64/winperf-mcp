{ code_uninstall.pas - part of winperf-mcp.iss: the uninstaller's two windows (screens U1 and
  U2 of build\p13-screens.md) and what it runs. Like Setup it never runs with administrator
  rights; the one administrator step is the program's own --uninstall-service. }

var
  UForm: TSetupForm;
  UMemo: TNewMemo;
  UNote: TNewStaticText;
  UChoice: Integer;
  UResult: String;
  UTitle: String; { the result window's title: "removed", or "not all removed" (Phase 14) }

procedure UCopyClick(Sender: TObject);
begin
  CopyMasked(UMemo);
end;

procedure UYesClick(Sender: TObject);
begin
  UChoice := 1;
  UForm.Close;
end;

procedure UNoClick(Sender: TObject);
begin
  UChoice := 0;
  UForm.Close;
end;

{ A window of the uninstaller's own with a text that scrolls. As a question it has [Uninstall]
  and [Cancel]; otherwise [Copy this text], the sentence about what Copy leaves out, and a
  button [Close]. UBuild makes it; UWindow shows it and returns True for Uninstall.
  (No line of this file may begin with a square bracket: Inno Setup reads it as a section.) }
procedure UBuild(const Title, Text: String; const Question: Boolean);
var
  B: TNewButton;
  Row: Integer;
begin
  { CreateCustomForm scales the size it is given for the display itself (Inno Setup's help):
    scaling it here as well made a window several times the screen on a 150% display, with
    its buttons out of reach (the second-laptop test, 2026-12-10). CI's lint refuses
    a scaled size in this call. }
  UForm := CreateCustomForm(620, 440, True, True);
  UForm.Caption := Title;
  Row := ScaleY(25);
  UNote := nil;
  if not Question then begin
    UNote := TNewStaticText.Create(UForm);
    UNote.Parent := UForm;
    UNote.AutoSize := False;
    UNote.WordWrap := True;
    UNote.Left := ScaleX(130);
    UNote.Width := UForm.ClientWidth - ScaleX(260);
    UNote.Caption := CopyNoteText;
    UNote.AdjustHeight;
    if UNote.Height > Row then Row := UNote.Height;
    UNote.Top := UForm.ClientHeight - Row - ScaleY(11) + (Row - UNote.Height) div 2;
  end;
  UMemo := TNewMemo.Create(UForm);
  UMemo.Parent := UForm;
  UMemo.Left := ScaleX(10);
  UMemo.Top := ScaleY(10);
  UMemo.Width := UForm.ClientWidth - ScaleX(20);
  UMemo.Height := UForm.ClientHeight - Row - ScaleY(31);
  UMemo.ScrollBars := ssVertical;
  UMemo.ReadOnly := True;
  UMemo.WordWrap := True;
  UMemo.Text := Text;
  B := TNewButton.Create(UForm);
  B.Parent := UForm;
  B.Top := UForm.ClientHeight - Row - ScaleY(11);
  B.Left := ScaleX(10);
  B.Width := ScaleX(110);
  B.Height := ScaleY(25);
  if Question then begin
    B.Caption := 'Uninstall';
    B.OnClick := @UYesClick;
  end else begin
    B.Caption := 'Copy this text';
    B.OnClick := @UCopyClick;
  end;
  B := TNewButton.Create(UForm);
  B.Parent := UForm;
  B.Top := UForm.ClientHeight - Row - ScaleY(11);
  B.Left := UForm.ClientWidth - ScaleX(120);
  B.Width := ScaleX(110);
  B.Height := ScaleY(25);
  if Question then B.Caption := 'Cancel' else B.Caption := 'Close';
  B.OnClick := @UNoClick;
  { The window opens with the right-hand button in focus, [Cancel] or [Close]. Left to itself
    it opened with the text in focus and all of it selected, which invited Ctrl+C: on the
    laptop that copied the real names into a note meant for sharing (2026-12-11). }
  UForm.ActiveControl := B;
end;

function UWindow(const Title, Text: String; const Question: Boolean): Boolean;
begin
  UChoice := 0;
  UBuild(Title, Text, Question);
  try
    UForm.ShowModal;
  finally
    UForm.Free;
  end;
  Result := UChoice = 1;
end;

#ifdef TestBuild
{ CI's check of the result window, which a silent uninstall never shows: the window is made
  but not shown, its Copy button's call is made, and what does not fit is written down. }
function UProblems: String;
var
  H, Bottom: Integer;
begin
  Result := '';
  Bottom := UForm.ClientHeight - ScaleY(11);
  H := UNote.Height;
  UNote.AdjustHeight;
  if UNote.Height > H then Result := Result + 'the sentence is cut off (' + IntToStr(H) + ' high, needs ' + IntToStr(UNote.Height) + ')' + NL;
  if UNote.Top + UNote.Height > Bottom then Result := Result + 'the sentence runs below the window''s edge' + NL;
  if UNote.Left < ScaleX(120) then Result := Result + 'the sentence lies over [Copy this text]' + NL;
  if UNote.Left + UNote.Width > UForm.ClientWidth - ScaleX(120) then Result := Result + 'the sentence lies over [Close]' + NL;
  if UMemo.Top + UMemo.Height > UNote.Top then Result := Result + 'the text box lies over the sentence' + NL;
  if UMemo.Height < ScaleY(200) then Result := Result + 'the text box is less than half the window' + NL;
  if Result = '' then Result := 'uninstaller layout: ok (window ' + IntToStr(UForm.ClientWidth) + 'x' + IntToStr(UForm.ClientHeight) + ', sentence ' + IntToStr(UNote.Height) + ' high)'
  else Result := 'uninstaller layout: PROBLEMS' + NL + Result;
end;

procedure UCopyTest;
var
  Path: String;
begin
  UBuild(UTitle, UResult, False);
  try
    CopyMasked(UMemo);
    Path := ExpandConstant('{param:LAYOUTCHECK|}');
    if Path <> '' then SaveStringToFile(Path, UProblems, False);
  finally
    UForm.Free;
  end;
end;
#endif

{ ---- the result's text (Phase 14, build\p14-batch4.md) -------------------------------------

  The result has up to three parts, always in this order, a part left out when it is empty:
    COULD NOT BE REMOVED   what should have gone and is still there: the administrator step's
                           failure, then each of the program's LEFT: lines, each with what the
                           person can still do when the program is gone;
    KEPT ON PURPOSE        each of the program's KEPT: lines: an entry that is the person's
                           own, a folder that holds files the program did not create;
    ONE FILE REMAINS UNTIL WINDOWS NEXT RESTARTS   the one renamed file.
  Before, the text was in the order things happened, so that what could not be removed could
  come last, under a first line that began with REMOVED.

  The first line, one of five (the test uninstaller_results has the list):
    REMOVED                                             nothing is left
    REMOVED, WITH n THING(S) FOR YOU TO KNOW            only the second and third parts
    NOT ALL REMOVED - n THING(S) COULD NOT BE REMOVED   anything in the first part
    NOT FINISHED                                        Windows' prompt was answered No, or
                                                        the administrator step ended with an
                                                        error and the service is still there
    The uninstaller was started with administrator rights.   refused, nothing changed }

{ How a person removes an AI app's entry by hand, for a line of the program that names the app
  ("... the entry in Claude desktop ..."). AppName is set to the app's name. Used for an entry
  that was kept and for one that could not be removed: the steps are the same. }
function EntrySteps(const Line: String; var AppName: String): String;
var
  C: Integer;
  AppFile: String;
begin
  AppName := 'An AI app';
  AppFile := 'its settings file';
  for C := 0 to 1 do
    if Has(Line, 'the entry in ' + Clients[C].Shown + ' ') then begin
      AppName := Clients[C].Shown;
      { its file as a path the person can open }
      if Has(Clients[C].FileLine, '\') then AppFile := Unmasked(Clients[C].FileLine);
    end;
  if AppName = 'Claude desktop' then
    Result := 'To remove it: start Claude desktop. It reports that winperf could not start and offers "Remove server".' + NL +
      'If it does not offer that: close Claude desktop completely, make a copy of' + NL
  else if AppName = 'Antigravity' then
    Result := 'To remove it: start Antigravity, open its list of MCP servers and use Delete on winperf.' + NL +
      'If it does not offer that: close Antigravity completely, make a copy of' + NL
  else
    Result := 'To remove it: close ' + AppName + ' completely, make a copy of' + NL;
  Result := Result + '   ' + AppFile + NL +
    'open the file in Notepad and, under "mcpServers", delete the part that starts with "winperf": { and ends with its closing }. If that leaves a comma directly before a }, or two commas in a row, delete one comma. Save.' + NL;
end;

{ What the screen says under a LEFT: line of the program. When the person reads it the program
  is gone, so nothing here says to run it again: each text is something that still works.
  The beginnings below are the program's own (src\setup\setup_cmds_win.c); the test
  uninstaller_results fails when one of them is no longer written there. }
function LeftAdvice(const Line: String): String;
var
  AppName: String;
begin
  { an entry: the program refuses to touch the file of an app that is running, and that is
    nearly always why an entry is left. Said only here: a kept entry gets the steps without it }
  if StartsWith(Line, 'LEFT: the entry in ') then
    Result := 'Usually the app was running: close it completely first.' + NL + EntrySteps(Line, AppName)
  else if StartsWith(Line, 'LEFT: this program''s record of registrations') then
    Result := 'No AI app was changed. If an AI app still has an entry named winperf, remove it there (Claude desktop: "Remove server"; Antigravity: Delete in its list of MCP servers). Then delete the folder ' + DataDir + ' yourself.' + NL
  else if StartsWith(Line, 'LEFT: this program''s record could not be removed') then
    Result := 'Delete registrations.json in ' + DataDir + ' yourself.' + NL
  else if StartsWith(Line, 'LEFT: its log (') or StartsWith(Line, 'LEFT: its older log (') then
    Result := 'Usually a program has the file open. Close your AI apps, then delete the folder ' + DataDir + '\logs yourself.' + NL
  else if StartsWith(Line, 'LEFT: its log folder (') then
    Result := 'Delete the folder ' + DataDir + '\logs yourself.' + NL
  else if StartsWith(Line, 'LEFT: its data folder (') then
    Result := 'Delete the folder ' + DataDir + ' yourself.' + NL
  else
    { a line this script does not know: the sentence used under every such line until Phase 14 }
    Result := 'The line above says what and why. Delete it yourself if you do not want it.' + NL;
end;

{ The parts under their headings, in their fixed order. Each item in Failed and Kept begins
  with an empty line and ends with a line break. }
function UParts(const Failed, Kept, Restart: String): String;
begin
  Result := '';
  if Failed <> '' then Result := Result + NL + 'COULD NOT BE REMOVED' + NL + Failed;
  if Kept <> '' then Result := Result + NL + 'KEPT ON PURPOSE' + NL + Kept;
  if Restart <> '' then Result := Result + NL + Restart;
end;

{ Everything the uninstaller does happens here, before Inno Setup removes its own files: the
  list (U1), the person's part, the administrator's part. Returning False stops the uninstall
  and leaves the uninstaller in place, which is what "Not finished" needs. }
function InitializeUninstall(): Boolean;
var
  HadService, Elevated: Boolean;
  Installed, S, Head, Failed, Kept, Restart, Params, AppName, Steps, Below, WhyStays, WhyGone: String;
  Lines: TArrayOfString;
  Code, I, State, NFailed, NKept, NOther: Integer;
begin
  Result := False;
  UTitle := 'winperf-mcp: removed';
  Elevated := IsAdmin;
#ifdef TestBuild
  { CI's runner is always elevated; a released uninstaller has no such switch }
  if Switch('ALLOWELEVATEDFORTEST', '') = 'yes' then Elevated := False;
#endif
  if Elevated then begin
    Head := 'The uninstaller was started with administrator rights.';
    UResult := Head + ' It does not need them: start it normally, from Windows Settings, Apps, Installed apps. If the background service is installed, Windows will ask for an administrator once, for that one step.' + NL + NL +
      'Nothing was changed on this PC.';
    { as in Setup: no window in a silent run; the text goes to the /RESULT file and the log,
      and nothing else is written. Returning False leaves everything in place. }
    SaveResult(UResult);
    if not UninstallSilent then SuppressibleMsgBox(UResult, mbError, MB_OK, IDOK);
    exit;
  end;
  HadService := ServiceInstalled and FileExists(ServiceExe);
  if HadService then Installed := ServiceExe else Installed := UserExe;

  S := 'Close your AI apps completely first, also from the icons near the clock. A running app rewrites its own settings file, so its entry cannot be removed.' + NL + NL +
       'AS YOU (' + Who + '):' + NL +
       '1. Remove the entry named winperf from each AI app where this program added it, with any options you added to it, and the backups it made. An entry whose command you pointed at something else is kept; you will be shown how to remove it.' + NL +
       '2. Remove this program''s record of those entries and its log (' + DataDir + ').' + NL;
  if HadService then
    S := S + '3. Remove the uninstaller and its folder (' + ExpandConstant('{app}') + ') and the "Installed apps" entry.' + NL + NL +
         'AS ADMINISTRATOR - Windows will ask once:' + NL +
         '4. Stop and remove the Windows service winperf-mcp, its settings, its event session and permission if there were any, and its log folder C:\ProgramData\winperf-mcp.' + NL +
         '5. ' + ServiceExe + ' is the program that does line 4, and a running program cannot delete its own file. It renames itself, and Windows deletes the renamed file and the folder the next time Windows restarts.' + NL + NL
  else
    S := S + '3. Remove winperf-mcp.exe, the uninstaller and their folder (' + ExpandConstant('{app}') + ') and the "Installed apps" entry.' + NL + NL;
  if HadService then
    S := S + 'Not removed: Windows'' own System log keeps its record that a service was installed, started and stopped, as it does for every service. Your AI apps'' own logs are theirs.' + NL
  else
    S := S + 'Not removed: your AI apps'' own logs, which are theirs.' + NL;
  if HadService then
    S := S + NL + 'WHEN WINDOWS ASKS: the prompt should name winperf-mcp.exe in ' + ProgramFilesDir + '. If it names anything else, choose No.' + NL;
  Log('--- what will be removed ---' + NL + S);
  if not UninstallSilent then
    if not UWindow('Remove winperf-mcp from this PC', S, True) then exit;

  { where each app's settings file is, while the record still says (for the "kept" text) }
  InitClients;
  if FileExists(Installed) then ReadClients(Installed);

  { as the person: the entries, the record, the log. The program says what it kept on purpose
    (KEPT:) and what it could not remove (LEFT:); each goes to its own part. }
  Failed := '';
  Kept := '';
  Restart := '';
  NFailed := 0;
  NKept := 0;
  if FileExists(Installed) and RunCapture(Installed, '--uninstall-user', Lines, Code) then begin
    { the screen shows only the KEPT: and LEFT: lines. A LEFT: line about an entry says "the
      reason is above": above it in what the program printed, which is kept here, in the log }
    Log('--- what --uninstall-user printed ---' + NL + Join(Lines, '  '));
    for I := 0 to GetArrayLength(Lines) - 1 do begin
      if StartsWith(Lines[I], 'KEPT: the entry in ') then begin
        NKept := NKept + 1;
        Steps := EntrySteps(Lines[I], AppName);
        Kept := Kept + NL + 'KEPT: AN ENTRY THAT IS YOURS' + NL +
          AppName + ' still has an entry named winperf. Its command was changed to start something other than this program''s installed copy, so it was not touched. (An entry you only added options to is not kept: it was removed with them.)' + NL +
          Steps;
      end else if StartsWith(Lines[I], 'KEPT:') then begin
        { a folder that holds files the program did not create: shown as the program says it }
        NKept := NKept + 1;
        Kept := Kept + NL + Lines[I] + NL;
        if StartsWith(Lines[I], 'KEPT: its log folder (') then
          Kept := Kept + 'What is in it is yours. The folder is ' + DataDir + '\logs: delete it yourself if you do not want it.' + NL
        else if StartsWith(Lines[I], 'KEPT: its data folder (') then
          Kept := Kept + 'What is in it is yours. The folder is ' + DataDir + ': delete it yourself if you do not want it.' + NL;
      end else if StartsWith(Lines[I], 'LEFT:') then begin
        NFailed := NFailed + 1;
        { the program's line about an entry ends "(the reason is above)". On this screen
          nothing is above it: the phrase is taken out, the steps follow, and the reason is in
          the log, with everything else the program printed }
        Steps := Lines[I];
        StringChangeEx(Steps, ' (the reason is above)', '', True);
        Failed := Failed + NL + Steps + NL + LeftAdvice(Lines[I]);
      end;
    end;
  end else begin
    NFailed := NFailed + 1;
    Failed := Failed + NL + 'LEFT: the program could not be run to remove what it wrote in your account (' + Installed + ').' + NL;
  end;

  { as administrator: the service, removed by its own copy in Program Files }
  State := 0;
  Code := 0;
  if HadService then begin
    Params := '--uninstall-service';
    if not UninstallSilent then Params := Params + ' --wait-on-error';
#ifdef TestBuild
    { CI cannot answer a prompt with No: a test build is told to act as if (as Setup's own
      /TESTFAIL=elevated-no). The step is not run, as after a real No. }
    if Switch('TESTFAIL', '') = 'elevated-no' then begin
      State := 3;
      Code := 1223;
    end;
    if Switch('TESTFAIL', '') = 'elevated-fail-service-stays' then begin
      State := 2;
      Code := 1;
    end;
#endif
    if State = 0 then begin
      if not ShellExec('runas', ServiceExe, Params, '', SW_SHOWNORMAL, ewWaitUntilTerminated, Code) then State := 3
      else if Code = 0 then State := 1
      else State := 2;
    end;
#ifdef TestBuild
    { nor can CI make the step fail. It ends with 1 in two kinds of case, and there is a switch
      for each. /TESTFAIL=elevated-fail-service-gone: the service was removed and a file stays
      (Windows refused the request to delete it at the next restart). The step is run for
      real, so that the PC is in that state, and its exit code is then read as 1.
      /TESTFAIL=elevated-fail-service-stays (above the step): the service could not be asked
      about, stopped or deleted. The step is not run, and its exit code is read as 1. }
    if (State = 1) and (Switch('TESTFAIL', '') = 'elevated-fail-service-gone') then begin
      State := 2;
      Code := 1;
    end;
#endif
    Log('the administrator step: state ' + IntToStr(State) + ', code ' + IntToStr(Code));
  end;
  { Two things the texts below say only when they are true. "Below": only when a part follows.
    Where the step's reason can be read: with windows the step's console stays open on an
    error (--wait-on-error) and shows it. A silent run does not pass that option, the console
    closes with the step, and nothing keeps its lines: neither this script, which cannot read
    an elevated program's output, nor any log. So a silent result does not point at one. }
  Below := '';
  if (Failed <> '') or (Kept <> '') then Below := ' What was kept on purpose or could not be removed is below.';
  if UninstallSilent then begin
    WhyStays := '. A silent run does not keep the step''s own lines, which say why: the command below, in an administrator terminal, shows them.';
    WhyGone := ' A silent run does not keep the step''s own lines, which say why.';
  end else begin
    WhyStays := '; its own window says why.';
    WhyGone := ' The step''s own window shows the line starting with LEFT and waits for Enter.';
  end;
  if State = 3 then begin
    Head := 'NOT FINISHED';
    UResult := Head + NL + NL +
      'The service was not removed: Windows asked for an administrator and the answer was No (Windows error ' + IntToStr(Code) + '). What belongs to your account was removed.' + Below + ' The service still runs. To remove it, run Uninstall again and approve the prompt, or from an administrator terminal:' + NL +
      '     & "' + ServiceExe + '" --uninstall-service' + NL +
      'The uninstaller and its "Installed apps" entry stay, so that Uninstall can be run again.' + NL + UParts(Failed, Kept, '');
    SaveResult(UResult);
    if not UninstallSilent then UWindow('winperf-mcp: not finished', UResult, False);
    exit;
  end;
  { The step ends with an error in more than one way (svc_install.c): the service could not be
    asked about, did not stop, or could not be deleted, and then it is still there; or it was
    removed and one file stays. Whether the service is still registered tells them apart, by
    the check Setup uses. Still there: not finished, and the uninstaller stays so that it can
    be run again. Until Phase 14 both were shown as one file that could not be removed, and
    the uninstaller removed itself. }
  if (State = 2) and ServiceInstalled then begin
    Head := 'NOT FINISHED';
    UResult := Head + NL + NL +
      'The service was not removed: the administrator step ended with an error (exit code ' + IntToStr(Code) + ')' + WhyStays + ' What belongs to your account was removed.' + Below + ' The service is still installed. To remove it, run Uninstall again, or from an administrator terminal:' + NL +
      '     & "' + ServiceExe + '" --uninstall-service' + NL +
      'The uninstaller and its "Installed apps" entry stay, so that Uninstall can be run again.' + NL + UParts(Failed, Kept, '');
    SaveResult(UResult);
    if not UninstallSilent then UWindow('winperf-mcp: not finished', UResult, False);
    exit;
  end;
  if State = 2 then begin
    { the service is gone and a file stays: the first thing in the first part }
    NFailed := NFailed + 1;
    Failed := NL + 'ONE FILE COULD NOT BE REMOVED' + NL +
      'Windows could not be asked to delete it (the step''s exit code was ' + IntToStr(Code) + ').' + WhyGone + ' Delete ' + ProgramFilesDir + ' yourself, as administrator.' + NL + Failed;
  end else if RenamedLeftover <> '' then
    Restart := LeftoverText;
  NOther := NKept;
  if Restart <> '' then NOther := NOther + 1;
  if NFailed > 0 then begin
    UTitle := 'winperf-mcp: not all removed';
    Head := 'NOT ALL REMOVED - ' + IntToStr(NFailed) + ' THING(S) COULD NOT BE REMOVED';
    if (Kept <> '') and (Restart <> '') then Head := Head + NL + 'Also below: what was kept on purpose, and what goes at the next restart.'
    else if Kept <> '' then Head := Head + NL + 'Also below: what was kept on purpose.'
    else if Restart <> '' then Head := Head + NL + 'Also below: what goes at the next restart.';
    UResult := Head + NL + UParts(Failed, Kept, Restart) + NL + 'Everything else on the list was removed.' + NL;
  end else if NOther > 0 then begin
    Head := 'REMOVED, WITH ' + IntToStr(NOther) + ' THING(S) FOR YOU TO KNOW';
    UResult := Head + NL + UParts(Failed, Kept, Restart) + NL + 'Everything else on the list was removed.' + NL;
  end else begin
    Head := 'REMOVED';
    UResult := Head + NL + NL + 'Nothing of winperf-mcp is left on this PC, in your account or in Windows.' + NL;
  end;
  Result := True;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usDone then begin
    SaveResult(UResult);
#ifdef TestBuild
    if Switch('COPYTEST', '') = 'yes' then UCopyTest;
#endif
    if not UninstallSilent then UWindow(UTitle, UResult, False);
  end;
end;

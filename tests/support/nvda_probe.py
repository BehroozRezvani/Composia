"""Loaded only in the isolated NVDA profile created by accessibility_tools.py."""
import json
import os
from pathlib import Path
import traceback

import core
import globalPluginHandler
import speech
import textInfos
import UIAHandler
import winUser
from NVDAObjects.UIA import UIA


def describe(obj):
    words = [s for s in speech.getObjectSpeech(obj) if isinstance(s, str)]
    return {"name": obj.name, "role": obj.role.name, "value": obj.value, "speech": " ".join(words)}


class GlobalPlugin(globalPluginHandler.GlobalPlugin):
    def __init__(self):
        super().__init__()
        self.hwnd = int(os.environ["COMPOSIA_TEST_HWND"])
        self.waiting = None
        core.callLater(500, self.inspect)

    def find(self, property_id, value):
        handler = UIAHandler.handler
        condition = handler.clientObject.CreatePropertyCondition(property_id, value)
        element = self.pane.FindFirstBuildCache(
            UIAHandler.TreeScope_Descendants, condition, handler.baseCacheRequest)
        return UIA(windowHandle=self.hwnd, UIAElement=element) if element else None

    def inspect(self):
        try:
            self.pane = UIAHandler.handler.clientObject.ElementFromHandle(self.hwnd)
            output = {}
            playback = os.environ["COMPOSIA_NVDA_PLAYBACK"] == "1"
            property_id = UIAHandler.UIA_NamePropertyId if playback else UIAHandler.UIA_AutomationIdPropertyId
            for identifier in json.loads(os.environ["COMPOSIA_NVDA_TARGETS"]):
                obj = self.find(property_id, identifier)
                output[identifier] = describe(obj)
                if identifier == "apply":
                    self.apply = obj
            if not playback:
                editor = self.find(UIAHandler.UIA_NamePropertyId, "Notes")
                output["document"] = editor.makeTextInfo(textInfos.POSITION_ALL).text
                output["navigation"] = []
                self.report = output
                core.callLater(15000, self.timeout)
                self.tab("device1")
                return
        except Exception:
            output = {"error": traceback.format_exc()}
        self.finish(output)

    def tab(self, target):
        self.waiting = target
        # Deliver Tab only to the fixture on its private desktop.
        winUser.PostMessage(self.hwnd, 0x100, 9, 1)
        winUser.PostMessage(self.hwnd, 0x101, 9, 0xC0000001)
        core.callLater(20, self.check_focus)

    def check_focus(self):
        if not self.waiting:
            return
        try:
            # The inactive desktop has no foreground focus for NVDA. Find the panel's
            # focused descendant without telling the adapter which row to inspect.
            obj = self.find(UIAHandler.UIA_HasKeyboardFocusPropertyId, True)
            if not obj or not obj.hasFocus or obj.UIAElement.currentAutomationId != self.waiting:
                core.callLater(20, self.check_focus)
                return
            self.report["navigation"].append(describe(obj))
            if self.waiting == "device1":
                self.tab("device2")
            else:
                self.waiting = "notification"
                # Keep the UIA client itself from focusing Apply before Invoke.
                client = UIAHandler.handler.clientObject
                previous = client.AutoSetFocus
                try:
                    client.AutoSetFocus = False
                    self.apply.UIAInvokePattern.Invoke()
                finally:
                    client.AutoSetFocus = previous
        except Exception:
            self.finish({"error": traceback.format_exc()})

    def event_UIA_notification(self, obj, nextHandler, **kwargs):
        nextHandler()
        if self.waiting != "notification" or obj.windowHandle != self.hwnd:
            return
        try:
            focus = self.find(UIAHandler.UIA_HasKeyboardFocusPropertyId, True)
            self.report["notification"] = {
                "source": obj.UIAElement.currentAutomationId,
                "text": kwargs["displayString"], "activity": kwargs["activityId"],
                "completed": kwargs["notificationKind"] == UIAHandler.NotificationKind_ActionCompleted,
                "important": kwargs["notificationProcessing"] == UIAHandler.NotificationProcessing_ImportantMostRecent,
                "focus": focus.UIAElement.currentAutomationId if focus and focus.hasFocus else None,
            }
            self.finish(self.report)
        except Exception:
            self.finish({"error": traceback.format_exc()})

    def timeout(self):
        if self.waiting:
            self.finish({"error": f"NVDA missed {self.waiting}", "navigation": self.report["navigation"]})

    def finish(self, output):
        self.waiting = None
        result = Path(os.environ["COMPOSIA_NVDA_RESULT"])
        tmp = result.with_suffix(".tmp")
        tmp.write_text(json.dumps(output), encoding="utf-8")
        tmp.replace(result)
        core.callLater(100, core.triggerNVDAExit)

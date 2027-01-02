using System;
using System.Globalization;

namespace Mkw100.Window
{
    // Numbers and times as a person says them.
    static class Texts
    {
        static readonly CultureInfo English = CultureInfo.GetCultureInfo("en-US");

        // "1.2.1+2027-01-01-078ea87" is 1.2.1 for the player.
        public static string Version(string version)
        {
            if (string.IsNullOrEmpty(version)) return "";
            int plus = version.IndexOf('+');
            return plus > 0 ? version.Substring(0, plus) : version;
        }

        // Rounded down: "5 GB free" must not be said when 4.6 are there.
        public static string Gigabytes(double gigabytes)
        {
            double shown = gigabytes < 10 ? Math.Floor(gigabytes * 10) / 10 : Math.Floor(gigabytes);
            return Math.Max(0, shown).ToString("0.#", English) + " GB";
        }

        public static string Racers(string racers)
        {
            double number;
            return double.TryParse(racers, NumberStyles.Any, English, out number) ? number.ToString("#,0", English) : racers;
        }

        public static string TimeLeft(double? seconds)
        {
            if (!seconds.HasValue || seconds.Value < 0) return "";
            if (seconds.Value < 50) return "Less than a minute left.";
            int minutes = (int)Math.Round(Math.Min(seconds.Value, 86400) / 60);
            return "About " + Minutes(Math.Max(1, minutes)) + " left.";
        }

        // "Running for 4:12", and "Running for 1:04:12" from an hour on.
        public static string Running(double seconds)
        {
            int all = (int)Math.Max(0, seconds), hours = all / 3600;
            return "Running for " + (hours == 0 ? "" : hours + ":") + (all / 60 % 60).ToString(hours == 0 ? "0" : "00", English) + ":" + (all % 60).ToString("00", English);
        }

        public static string Minutes(int minutes)
        {
            if (minutes < 60) return minutes == 1 ? "1 minute" : minutes + " minutes";
            int hours = minutes / 60, rest = minutes % 60 / 5 * 5;
            return (hours == 1 ? "1 hour" : hours + " hours") + (rest == 0 ? "" : " " + rest + " minutes");
        }

        // " today at 14:32", " on 28 December", or nothing.
        public static string When(DateTime? then, DateTime now)
        {
            if (!then.HasValue) return "";
            int days = (now.Date - then.Value.Date).Days;
            if (days == 0 || days == 1) return (days == 0 ? " today at " : " yesterday at ") + then.Value.ToString("HH:mm", English);
            return " on " + then.Value.ToString("d MMMM", English);
        }

        public static string WithStop(string sentence)
        {
            if (string.IsNullOrEmpty(sentence)) return "";
            return ".!?:".IndexOf(sentence[sentence.Length - 1]) >= 0 ? sentence : sentence + ".";
        }

        // "Git", "Git and .NET", "Git, .NET and Python"
        public static string List(System.Collections.Generic.IList<string> names)
        {
            string text = "";
            for (int i = 0; i < names.Count; i++) text += (i == 0 ? "" : i == names.Count - 1 ? " and " : ", ") + names[i];
            return text;
        }
    }
}

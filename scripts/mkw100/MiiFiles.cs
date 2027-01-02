// Reads Wii Miis, puts one or many into a Wii Mii database (RFL_DB.dat), and many into the folder of the
// computer racers (UserData/Miis). Used by my-mii.ps1, which compiles it with Windows' own C# compiler:
// C# 5 only, no packages.
//
// RFL_DB.dat: "RNOD", 100 places of 74 bytes from 0x4, 0x80 at 0x1CEC, "RNHD" + FFFFFFFF at 0x1D00,
// CRC-16 (0x1021, start 0) over the first 0x1F1DE bytes behind them; 779,968 bytes in all. A place whose
// Mii ID (0x18-0x1F) is 0 is empty. Mii files are untrusted: Problem() has the limits the game's own
// Mii library checks, as Problem() in runtime/src/hle/mii_racers.cpp. Keep the two alike.
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;

namespace Mkw100
{
    public sealed class Mii
    {
        public byte[] Raw;
        public string Name;
        public string Creator;
        public int Colour;
        public bool Girl;
        public int Height;
        public int Weight;
        public string Source;   // the file it came from
        public override string ToString() { return Name; }
    }

    // A Mii or a whole file that can't be used, and why, in words for the player.
    public sealed class LeftOut
    {
        public byte[] Raw;      // null for a whole file
        public string Name;     // the Mii's name, "" when it has none; the file's for a whole file
        public string Why;
        public string Source;
    }

    // What became of many Miis that were copied at once.
    public sealed class Copied
    {
        public int New;         // got a place of their own
        public int Changed;     // are where one with the same ID was
        public int There;       // were there already, exactly like this
        public int SameId;      // not copied: a later one of them has the same ID
        public int NoRoom;
        public string Limit;    // why those had no room
    }

    public static class MiiFiles
    {
        public const int RawSize = 74, StoreSize = 76, Places = 100;
        public const int DatabaseSize = 779968, ChecksumAt = 0x1F1DE;
        const long MaxDatabaseSize = 4 << 20;
        public const int RacerMiis = 2000, RacerFiles = 10000;   // what the game reads of UserData/Miis: kMaxPool and kMaxFiles in mii_racers.cpp

        public static readonly string[] Colours = {
            "Red", "Orange", "Yellow", "Light green", "Green", "Blue", "Light blue", "Pink", "Purple", "Brown", "White", "Black" };

        public static int Checksum(byte[] data, int size)
        {
            int crc = 0;
            for (int i = 0; i < size; ++i)
            {
                crc ^= data[i] << 8;
                for (int bit = 0; bit < 8; ++bit) crc = (crc & 0x8000) != 0 ? (crc << 1 ^ 0x1021) & 0xFFFF : crc << 1;
            }
            return crc & 0xFFFF;
        }

        static int U16(byte[] d, int at) { return d[at] << 8 | d[at + 1]; }
        static int Bits(byte[] d, int at, int shift, int count) { return U16(d, at) >> shift & ((1 << count) - 1); }

        // What is wrong with a Mii, or null.
        public static string Problem(byte[] d)
        {
            // Not the top bit of the first two bytes: RFLiConvertRaw2InfoCore (0x800C6C60) drops it, and many Miis have it set.
            int month = Bits(d, 0x00, 10, 4), day = Bits(d, 0x00, 5, 5);
            int[] days = { 0, 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
            if (month > 12 || (month == 0) != (day == 0) || (month != 0 && day > days[month])) return "birthday";
            if (Bits(d, 0x00, 1, 4) > 11) return "favourite colour";
            if (U16(d, 0x02) == 0) return "no name";
            if (d[0x16] > 0x80 || d[0x17] > 0x80) return "height or weight";
            if (Empty(d, 0)) return "no Mii ID";
            if (Bits(d, 0x20, 13, 3) > 7 || Bits(d, 0x20, 10, 3) > 5 || Bits(d, 0x20, 6, 4) > 11) return "face";
            if ((d[0x18] & 0xA0) == 0 && Bits(d, 0x20, 2, 1) == 0) return "special Mii that may mingle";
            if (Bits(d, 0x22, 9, 7) > 71) return "hair";
            if (Bits(d, 0x24, 11, 5) > 23 || Bits(d, 0x24, 6, 5) > 11) return "eyebrows";
            if (Bits(d, 0x26, 9, 4) > 8 || Bits(d, 0x26, 4, 5) < 3 || Bits(d, 0x26, 4, 5) > 18 || Bits(d, 0x26, 0, 4) > 12) return "eyebrows";
            if (Bits(d, 0x28, 10, 6) > 47 || Bits(d, 0x28, 5, 5) > 7 || Bits(d, 0x28, 0, 5) > 18) return "eyes";
            if (Bits(d, 0x2A, 13, 3) > 5 || Bits(d, 0x2A, 9, 4) > 7 || Bits(d, 0x2A, 5, 4) > 12) return "eyes";
            if (Bits(d, 0x2C, 12, 4) > 11 || Bits(d, 0x2C, 8, 4) > 8 || Bits(d, 0x2C, 3, 5) > 18) return "nose";
            if (Bits(d, 0x2E, 11, 5) > 23 || Bits(d, 0x2E, 9, 2) > 2 || Bits(d, 0x2E, 5, 4) > 8 || Bits(d, 0x2E, 0, 5) > 18) return "mouth";
            if (Bits(d, 0x30, 12, 4) > 8 || Bits(d, 0x30, 9, 3) > 5 || Bits(d, 0x30, 5, 4) > 7 || Bits(d, 0x30, 0, 5) > 20) return "glasses";
            if (Bits(d, 0x32, 9, 3) > 7 || Bits(d, 0x32, 5, 4) > 8 || Bits(d, 0x32, 0, 5) > 16) return "moustache";
            if (Bits(d, 0x34, 11, 4) > 8 || Bits(d, 0x34, 6, 5) > 30 || Bits(d, 0x34, 1, 5) > 16) return "mole";
            return null;
        }

        // The same for a player.
        static string Why(string problem)
        {
            switch (problem)
            {
                case "birthday": return "Its birthday is not a real date.";
                case "favourite colour": return "Its favourite colour is not one of the Wii's twelve.";
                case "no name": return "It has no name. A Mii on the Wii needs one.";
                case "height or weight": return "It is taller or wider than a Mii on the Wii can be.";
                case "no Mii ID": return "It has no Mii ID, so the Wii takes its place for an empty one.";
                case "special Mii that may mingle": return "It is a special Mii (golden trousers) with Mingle on. The Wii does not allow that.";
                default: return "The shape, size or place of its " + problem + " is not one the Wii has.";
            }
        }

        // As the game's RFLiIsValidID (0x800C7490): all eight bytes.
        static bool Empty(byte[] d, int at)
        {
            for (int i = 0x18; i < 0x20; ++i) if (d[at + i] != 0) return false;
            return true;
        }

        // As the Mii goes into the game's database. A temporary ID (0x20 in its first byte), which some programs give, is refused there by
        // RFLiGetCharData (0x800C6C24): the Mii would take a place and never be seen. So it becomes an ordinary one.
        static byte[] ForDatabase(byte[] raw)
        {
            if ((raw[0x18] & 0x20) == 0) return raw;
            var copy = (byte[])raw.Clone();
            copy[0x18] = (byte)(copy[0x18] & ~0x20 | 0x80);
            return copy;
        }

        static string Text(byte[] d, int at)
        {
            var text = new StringBuilder();
            for (int i = 0; i < 10; ++i)
            {
                char c = (char)U16(d, at + 2 * i);
                if (c == 0) break;
                text.Append(char.IsControl(c) || char.IsSurrogate(c) ? '?' : c);
            }
            return text.ToString();
        }

        static Mii Make(byte[] raw, string source)
        {
            return new Mii {
                Raw = raw, Source = source, Name = Text(raw, 0x02), Creator = Text(raw, 0x36), Colour = Bits(raw, 0x00, 1, 4),
                Girl = Bits(raw, 0x00, 14, 1) != 0, Height = raw[0x16], Weight = raw[0x17] };
        }

        static byte[] Slice(byte[] data, int at, int size)
        {
            var part = new byte[size];
            Buffer.BlockCopy(data, at, part, 0, size);
            return part;
        }

        static byte[] ReadShared(string path, long most)
        {
            using (var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
            {
                if (file.Length > most) throw new InvalidDataException("This is not a Wii Mii file: it is too big.");
                var data = new byte[file.Length];
                int got = 0;
                while (got < data.Length)
                {
                    int n = file.Read(data, got, data.Length - got);
                    if (n == 0) throw new InvalidDataException("The file is cut short.");
                    got += n;
                }
                return data;
            }
        }

        static bool IsDatabase(byte[] d)
        {
            return d.Length >= 4 + Places * RawSize && d[0] == 'R' && d[1] == 'N' && d[2] == 'O' && d[3] == 'D';
        }

        static string Hex(byte[] d, int at, int size) { return BitConverter.ToString(d, at, size); }

        // The same for two Miis that are alike in everything, and for two that the game takes for the same one.
        public static string Key(byte[] raw) { return Hex(raw, 0, RawSize); }
        public static string Id(byte[] raw) { return Hex(raw, 0x18, 8); }

        // The good Miis of a file: a Mii file of 74 or 76 bytes, or a database. Only reads. The Miis that can't be used go to
        // leftOut; without that list a database's are left out silently and one alone is an error, as a whole file always is.
        public static List<Mii> Read(string path) { return Read(path, null); }
        public static List<Mii> Read(string path, List<LeftOut> leftOut)
        {
            byte[] data = ReadShared(path, MaxDatabaseSize);
            var miis = new List<Mii>();
            if (data.Length == RawSize || data.Length == StoreSize)
            {
                if (data.Length == StoreSize && Checksum(data, StoreSize) != 0)
                    throw new InvalidDataException("This Mii file is damaged (its checksum is wrong).");
                byte[] raw = Slice(data, 0, RawSize);
                if (leftOut == null) Check(raw);
                Sort(raw, path, miis, leftOut);
                return miis;
            }
            if (IsDatabase(data))
            {
                for (int i = 0; i < Places; ++i)
                {
                    int at = 4 + i * RawSize;
                    // A Mii that only lacks its ID still has its name: an empty place has neither.
                    if (Empty(data, at) && U16(data, at + 0x02) == 0) continue;
                    Sort(Slice(data, at, RawSize), path, miis, leftOut);
                }
                return miis;
            }
            int size = data.Length;
            if (size == 92 || size == 96 || size == 72 || size == 88 || size == 48 || size == 68)
                throw new InvalidDataException("This looks like a 3DS, Wii U or Switch Mii. The game only knows Wii Miis.");
            throw new InvalidDataException("This is not a Wii Mii file (74 or 76 bytes) and not an RFL_DB.dat.");
        }

        static void Sort(byte[] raw, string path, List<Mii> miis, List<LeftOut> leftOut)
        {
            string problem = Problem(raw);
            if (problem == null) miis.Add(Make(raw, path));
            else if (leftOut != null) leftOut.Add(new LeftOut { Raw = raw, Name = Text(raw, 0x02), Why = Why(problem), Source = path });
        }

        static void Check(byte[] raw)
        {
            string problem = Problem(raw);
            if (problem != null) throw new InvalidDataException("This is not a valid Wii Mii (" + problem + ").");
        }

        public static byte[] NewDatabase()
        {
            var data = new byte[DatabaseSize];
            data[0] = (byte)'R'; data[1] = (byte)'N'; data[2] = (byte)'O'; data[3] = (byte)'D';
            data[0x1CEC] = 0x80;
            data[0x1D00] = (byte)'R'; data[0x1D01] = (byte)'N'; data[0x1D02] = (byte)'H'; data[0x1D03] = (byte)'D';
            for (int i = 0x1D04; i < 0x1D08; ++i) data[i] = 0xFF;
            Seal(data);
            return data;
        }

        static void Seal(byte[] data)
        {
            int crc = Checksum(data, ChecksumAt);
            data[ChecksumAt] = (byte)(crc >> 8);
            data[ChecksumAt + 1] = (byte)crc;
        }

        // A copy of the database (null: a new one) with the Mii in it. A Mii with the same ID is replaced,
        // so a changed Mii doesn't come twice. All others stay.
        public static byte[] With(byte[] database, Mii mii)
        {
            Check(mii.Raw);
            byte[] data = Open(database);
            byte[] raw = ForDatabase(mii.Raw);
            int place = PlaceFor(data, raw);
            if (place < 0) throw new InvalidDataException("The game already has 100 Miis, the most it can hold.");
            Buffer.BlockCopy(raw, 0, data, place, RawSize);
            Seal(data);
            return data;
        }

        static byte[] Open(byte[] database)
        {
            byte[] data = database == null ? NewDatabase() : (byte[])database.Clone();
            if (data.Length != DatabaseSize || !IsDatabase(data) || Checksum(data, ChecksumAt) != U16(data, ChecksumAt))
                throw new InvalidDataException("The game's own Mii database is damaged. It was not changed.");
            return data;
        }

        // Where a Mii goes: the place of the one with the same ID, or the first empty one; -1 when all are taken.
        static int PlaceFor(byte[] data, byte[] raw)
        {
            for (int i = 0; i < Places; ++i)
            {
                int at = 4 + i * RawSize;
                bool same = !Empty(data, at);
                for (int k = 0x18; k < 0x20 && same; ++k) same = data[at + k] == raw[k];
                if (same) return at;
            }
            for (int i = 0; i < Places; ++i)
                if (Empty(data, 4 + i * RawSize)) return 4 + i * RawSize;
            return -1;
        }

        // Writes the Mii into the database file. The old file stays beside it as RFL_DB.dat.bak.
        public static void Import(string databasePath, Mii mii)
        {
            byte[] old = File.Exists(databasePath) ? ReadShared(databasePath, MaxDatabaseSize) : null;
            Write(databasePath, old, With(old, mii));
        }

        // Puts many Miis into the database file at once, in this order. Of those with the same ID only the last one counts, as if
        // they were copied one after the other. Nothing is written when nothing changes, so RFL_DB.dat.bak stays too.
        public static Copied ImportAll(string databasePath, Mii[] miis)
        {
            byte[] old = File.Exists(databasePath) ? ReadShared(databasePath, MaxDatabaseSize) : null;
            byte[] data = Open(old);
            var last = new Dictionary<string, int>();
            for (int i = 0; i < miis.Length; ++i) { Check(miis[i].Raw); last[Id(ForDatabase(miis[i].Raw))] = i; }
            var done = new Copied { Limit = "the game has room for 100 Miis" };
            for (int i = 0; i < miis.Length; ++i)
            {
                byte[] raw = ForDatabase(miis[i].Raw);
                if (last[Id(raw)] != i) { ++done.SameId; continue; }
                int place = PlaceFor(data, raw);
                if (place < 0) { ++done.NoRoom; continue; }
                if (Hex(data, place, RawSize) == Key(raw)) { ++done.There; continue; }
                if (Empty(data, place)) ++done.New; else ++done.Changed;
                Buffer.BlockCopy(raw, 0, data, place, RawSize);
            }
            if (done.New + done.Changed > 0) { Seal(data); Write(databasePath, old, data); }
            return done;
        }

        // Puts many Miis into the folder of the computer racers, each as a file of its own. No file there is changed or deleted,
        // and two Miis with the same ID can both race.
        public static Copied AddFiles(string folder, Mii[] miis)
        {
            Directory.CreateDirectory(folder);
            var there = new HashSet<string>();
            string[] old = Directory.GetFiles(folder);
            foreach (string file in old)
            {
                try { foreach (Mii mii in Read(file)) there.Add(Key(mii.Raw)); }
                catch (InvalidDataException) { }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
            int files = old.Length;
            var done = new Copied();
            foreach (Mii mii in miis)
            {
                Check(mii.Raw);
                if (there.Contains(Key(mii.Raw))) { ++done.There; continue; }
                if (there.Count >= RacerMiis || files >= RacerFiles)
                {
                    done.Limit = there.Count >= RacerMiis ? "the game reads 2,000 Miis of this folder" : "the game reads 10,000 files of this folder";
                    ++done.NoRoom;
                    continue;
                }
                WriteNew(folder, mii);
                there.Add(Key(mii.Raw));
                ++files;
                ++done.New;
            }
            return done;
        }

        // "Mii Anna.mii", then "Mii Anna 2.mii". With "Mii " in front no name is one that Windows keeps for itself.
        static void WriteNew(string folder, Mii mii)
        {
            string name = "Mii " + mii.Name;
            foreach (char bad in Path.GetInvalidFileNameChars()) name = name.Replace(bad, '_');
            name = name.TrimEnd();
            string path = Path.Combine(folder, name + ".mii");
            for (int i = 2; File.Exists(path) || Directory.Exists(path); ++i) path = Path.Combine(folder, name + " " + i + ".mii");
            using (var file = new FileStream(path, FileMode.CreateNew, FileAccess.Write)) file.Write(mii.Raw, 0, RawSize);
        }

        static void Write(string databasePath, byte[] old, byte[] data)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(databasePath));
            string fresh = databasePath + ".new";
            File.WriteAllBytes(fresh, data);
            if (old == null) File.Move(fresh, databasePath);
            else File.Replace(fresh, databasePath, databasePath + ".bak");
        }
    }
}

using System;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Animation;

namespace Mkw100.Window
{
    // The bar of the working page. What is filled glides to its new end, and a light stripe keeps running through it, so that a
    // slow step does not look like a window that hangs. The build needs the processor: only the places of two things are ever
    // moved, nothing is laid out again for it, and everything stands still while nobody can see it.
    sealed class WorkBar : ProgressBar
    {
        const double Least = 32;        // this much is always filled, so that the stripe can be seen from the first moment
        const double Apart = 200;       // from one stripe to the next
        const int PicturesPerSecond = 30;
        readonly TranslateTransform end = new TranslateTransform(), stripe = new TranslateTransform();
        FrameworkElement track, light;
        double? posed;
        bool resting;

        // Windows can be told to do without moving things: Settings, Accessibility, Visual effects. Tests put their own answer in place.
        internal static Func<bool> MayMove = () => SystemParameters.ClientAreaAnimation;

        public WorkBar()
        {
            Style = Ui.Style("Bar");
            IsVisibleChanged += delegate { Look(); };
        }

        public bool Moving { get; private set; }

        // The window is minimised, which a control does not notice.
        public bool Resting { get { return resting; } set { resting = value; Look(); } }

        // For tests: how much is filled at this moment, and where the stripe is.
        internal double Filled { get { return Room <= 0 ? 1 : 1 + end.X / Room; } }
        internal double Stripe { get { return stripe.X; } }

        // For the pictures: the stripe at a place of its own, without moving.
        internal void Pose(double at) { posed = at; Look(); }

        double Room { get { return track == null ? 0 : track.ActualWidth - Least; } }

        public override void OnApplyTemplate()
        {
            base.OnApplyTemplate();
            track = (FrameworkElement)GetTemplateChild("Track");
            light = (FrameworkElement)GetTemplateChild("Light");
            ((FrameworkElement)GetTemplateChild("Full")).RenderTransform = end;
            ((Border)light).Background = Stripes();
            track.SizeChanged += delegate
            {
                track.Clip = new RectangleGeometry(new Rect(track.RenderSize), 8, 8);
                MoveEnd(false);
            };
            MoveEnd(false);
            Look();
        }

        // Its parts can't be in Styles.xaml: what is in a template can't be moved any more.
        Brush Stripes()
        {
            var brush = new LinearGradientBrush
            {
                MappingMode = BrushMappingMode.Absolute, SpreadMethod = GradientSpreadMethod.Repeat, Transform = stripe,
                StartPoint = new Point(0, 0), EndPoint = new Point(Apart * 0.8, Apart * 0.4)        // leaning, and Apart from one to the next along the bar
            };
            Color none = Color.FromArgb(0, 255, 255, 255);
            brush.GradientStops.Add(new GradientStop(none, 0.22));
            brush.GradientStops.Add(new GradientStop(Color.FromArgb(0xA8, 255, 255, 255), 0.5));
            brush.GradientStops.Add(new GradientStop(none, 0.78));
            return brush;
        }

        // Starts or stops what moves. Called again and again: the switch of Windows may change while the page is open.
        public void Look()
        {
            if (light == null) return;
            bool move = IsVisible && !resting && MayMove();
            light.Visibility = move || posed.HasValue ? Visibility.Visible : Visibility.Hidden;
            if (!move && posed.HasValue) stripe.X = posed.Value;
            if (move == Moving) return;
            Moving = move;
            stripe.BeginAnimation(TranslateTransform.XProperty, move ? Steady(new DoubleAnimation(0, Apart, TimeSpan.FromSeconds(2)) { RepeatBehavior = RepeatBehavior.Forever }) : null);
            if (!move) MoveEnd(false);
        }

        protected override void OnValueChanged(double before, double now)
        {
            base.OnValueChanged(before, now);
            MoveEnd(Moving && now > before);        // back to the start, for another job, it jumps
        }

        void MoveEnd(bool glide)
        {
            double to = -(1 - Value) * Math.Max(0, Room);
            if (glide)
            {
                end.BeginAnimation(TranslateTransform.XProperty, Steady(new DoubleAnimation(to, TimeSpan.FromMilliseconds(600)) { EasingFunction = new QuadraticEase { EasingMode = EasingMode.EaseOut } }));
                return;
            }
            end.BeginAnimation(TranslateTransform.XProperty, null);
            end.X = to;
        }

        static DoubleAnimation Steady(DoubleAnimation one)
        {
            Timeline.SetDesiredFrameRate(one, PicturesPerSecond);
            return one;
        }
    }
}

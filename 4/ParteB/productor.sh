#Productor
for i in {1..10}
do
   echo "Insertando $i"
   echo $i > /dev/prodcons
   sleep 0.4
done
